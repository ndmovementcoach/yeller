/*
 * Yeller — a cheap yellow screen that remembers for you.
 *
 * Board : ESP32-2432S028x ("Cheap Yellow Display", CYD)
 * Frame : Arduino ESP32 core 2.x / 3.x
 * Libs  : LovyanGFX and ArduinoJson 7 (install both from Library Manager)
 *         plus the qrcodegen files beside this sketch.
 *
 * Open this folder in the Arduino IDE and press Upload.
 * Keep yeller.h beside this file.
 *
 * What v0.2 does
 *   - one reminder at a time with a daily due time (or "any time")
 *   - touch: Done / Later, plus Now / Today / Done tabs
 *   - top-bar SETUP chip shows a QR code for the phone page and the IP
 *   - onboard RGB LED: green waiting, amber due soon, red overdue, white clear
 *   - serves a small phone-friendly page at http://yeller.local
 *     (or http://192.168.4.1 when the board makes its own Wi-Fi)
 *
 * No PIR, no buzzer, no extra parts.
 *
 * MIT licensed. See README.md for the wiring-free build guide.
 */

#include "yeller.h"

/* Live debug state (serial log + /debug page) */
static int      pirRaw    = LOW;
static uint32_t lastDebug = 0;

/* ------------------------------------------------------------------ */
/*  Time helpers                                                      */
/* ------------------------------------------------------------------ */

static int nowMinutes() {
  struct tm t;
  if (!getLocalTime(&t, 20)) return -1;
  return t.tm_hour * 60 + t.tm_min;
}

static uint32_t todayEpochDay() {
  struct tm t;
  if (!getLocalTime(&t, 20)) return 0;
  t.tm_hour = 0; t.tm_min = 0; t.tm_sec = 0; t.tm_isdst = -1;
  time_t e = mktime(&t);
  if (e <= 0) return 0;
  return (uint32_t)(e / 86400);
}

static String nowClock() {
  struct tm t;
  if (!getLocalTime(&t, 50)) return "--:--";
  char buf[10];
  if (clock24) {
    strftime(buf, sizeof(buf), "%H:%M", &t);
  } else {
    int h = t.tm_hour % 12; if (h == 0) h = 12;
    snprintf(buf, sizeof(buf), "%d:%02d%s", h, t.tm_min, t.tm_hour >= 12 ? "pm" : "am");
  }
  return String(buf);
}

static String fmtHHMM(uint16_t m) {
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", (int)(m / 60), (int)(m % 60));
  return String(buf);
}

static String fmtSpan(int mins) {
  if (mins < 0) mins = -mins;
  int h = mins / 60, m = mins % 60;
  char buf[16];
  if (h > 0 && m > 0) snprintf(buf, sizeof(buf), "%dh %02dm", h, m);
  else if (h > 0)     snprintf(buf, sizeof(buf), "%dh", h);
  else                snprintf(buf, sizeof(buf), "%dm", m);
  return String(buf);
}

static String tzLabel() {
  if (tzMode == "sydney") return "Australia/Sydney";
  if (tzMode == "utc")    return "UTC";
  int a = tzOffset < 0 ? -tzOffset : tzOffset;
  char buf[24];
  snprintf(buf, sizeof(buf), "UTC%s%d:%02d", tzOffset >= 0 ? "+" : "-", a / 60, a % 60);
  return String(buf);
}

static void applyTimezone() {
  const char* tz = "AEST-10AEDT,M10.1.0,M4.1.0/3";
  static char buf[24];
  if (tzMode == "utc") {
    tz = "UTC0";
  } else if (tzMode == "manual") {
    int a = tzOffset < 0 ? -tzOffset : tzOffset;
    // POSIX offsets are inverted: UTC-10 means ten hours east of UTC.
    int sign = tzOffset >= 0 ? -1 : 1;
    if (a % 60) snprintf(buf, sizeof(buf), "UTC%c%d:%02d", sign > 0 ? '+' : '-', a / 60, a % 60);
    else        snprintf(buf, sizeof(buf), "UTC%c%d", sign > 0 ? '+' : '-', a / 60);
    tz = buf;
  }
  setenv("TZ", tz, 1);
  tzset();
}

static bool isNight() {
  if (nightMode == "off") return false;
  int nm = nowMinutes();
  bool sched = false;
  if (nm >= 0) {
    int s = (int)nightStart, e = (int)nightEnd;
    if (s != e) sched = (s < e) ? (nm >= s && nm < e) : (nm >= s || nm < e);
  }
  if (nightMode == "schedule") return sched;
  if (nightMode == "ldr") {
    // Use LDR when we have a reading; fall back to schedule.
    if (ldrRaw > 0) return ldrDark;
    return sched;
  }
  return sched;
}

static void applyDisplay() {
  bool dim = isNight() && millis() > wakeUntil;
  uint8_t b = dim ? nightDisp : dispBright;
  tft.setBrightness(b);
  bool off = (b == 0);
  if (off != displayOff) {
    displayOff = off;
    if (!off) render(); // waking up: redraw
  }
}

static void readLdr() {
  // CYD LDR on GPIO34. On many boards: low = bright/backlight spill, high = dark.
  // Backlight affects readings, so sample and smooth; user can calibrate threshold.
  int raw = analogRead(PIN_LDR);
  ldrRaw = (ldrRaw == 0) ? raw : (int)((ldrRaw * 7 + raw) / 8);
  ldrDark = ldrRaw >= (int)ldrThreshold;
}

static uint32_t wakeRemaining() {
  return (wakeUntil > millis()) ? (wakeUntil - millis()) / 1000 : 0;
}

static uint8_t liveBrightness() {
  return (isNight() && millis() > wakeUntil) ? nightDisp : dispBright;
}

static void debugLine() {
  Serial.printf("DBG up=%lus ldr=%d smooth=%d dark=%s thr=%d night=%s(%s) disp=%d pir=%s IO22=%s wake=%lus wifi=%s\n",
    (unsigned long)(millis() / 1000),
    analogRead(PIN_LDR), ldrRaw,
    ldrDark ? "Y" : "N", ldrThreshold,
    nightMode.c_str(), isNight() ? "on" : "off", liveBrightness(),
    pirEnabled ? "on" : "off", pirRaw == HIGH ? "HIGH" : "LOW",
    (unsigned long)wakeRemaining(),
    (WiFi.status() == WL_CONNECTED) ? "STA" : (apMode ? "AP" : "off"));
}

/* ------------------------------------------------------------------ */
/*  Small helpers                                                     */
/* ------------------------------------------------------------------ */

static String makeId() {
  uint32_t r = (uint32_t)esp_random();
  char buf[12];
  snprintf(buf, sizeof(buf), "%08lx", (unsigned long)r);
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

static bool isDoneToday(const Task& t) {
  return t.doneDay != 0 && (today == 0 || t.doneDay == today);
}

static bool isDeferred(const Task& t) {
  uint32_t d = today ? today : 1;
  return deferredId.length() && t.id == deferredId && deferredDay == d;
}

static int doneTodayCount() {
  int n = 0;
  for (auto& t : tasks) if (isDoneToday(t)) n++;
  return n;
}

static int openTodayCount() {
  int n = 0;
  for (auto& t : tasks) if (!isDoneToday(t)) n++;
  return n;
}

/* Choose what the screen should show: overdue timed tasks first, then the
 * next timed one, then any untimed tasks. A task sent "Later" is skipped
 * until tomorrow. */
static Task* pickCurrent() {
  int nm = nowMinutes();
  if (nm < 0) nm = 0;

  Task* best = nullptr;
  uint16_t bestDue = 0;

  for (auto& t : tasks) {
    if (isDoneToday(t) || isDeferred(t)) continue;
    if (t.due > 0 && t.due <= nm) {
      if (!best || t.due < bestDue) { best = &t; bestDue = t.due; }
    }
  }
  if (best) return best;

  for (auto& t : tasks) {
    if (isDoneToday(t) || isDeferred(t)) continue;
    if (t.due > nm) {
      if (!best || t.due < bestDue) { best = &t; bestDue = t.due; }
    }
  }
  if (best) return best;

  for (auto& t : tasks) {
    if (isDoneToday(t) || isDeferred(t)) continue;
    if (t.due == 0) return &t;
  }
  return nullptr;
}

static Task* currentTask() {
  return pickCurrent();
}

static void ensureCurrent() {
  Task* c = currentTask();
  currentId = c ? c->id : "";
}

/* ------------------------------------------------------------------ */
/*  Storage (NVS)                                                     */
/* ------------------------------------------------------------------ */

static void saveState() {
  JsonDocument doc;
  doc["ssid"] = ssid;
  doc["pass"] = pass;
  doc["tzMode"] = tzMode;
  doc["tzOffset"] = tzOffset;
  doc["clock24"] = clock24;
  doc["dispBright"] = dispBright;
  doc["ledBright"] = ledBright;
  doc["nightMode"] = nightMode;
  doc["nightStart"] = nightStart;
  doc["nightEnd"] = nightEnd;
  doc["nightDisp"] = nightDisp;
  doc["nightLed"] = nightLed;
  doc["ldrThreshold"] = ldrThreshold;
  doc["pirEnabled"] = pirEnabled;
  doc["wakeSec"] = wakeSec;
  doc["currentId"] = currentId;
  doc["deferredId"] = deferredId;
  doc["deferredDay"] = deferredDay;
  JsonArray arr = doc["tasks"].to<JsonArray>();
  for (auto& t : tasks) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = t.id;
    o["title"] = t.title;
    o["due"] = t.due;
    o["doneDay"] = t.doneDay;
  }
  String out;
  serializeJson(doc, out);
  prefs.putString("state", out);
  lastSave = millis();
}

static void loadState() {
  String raw = prefs.getString("state", "");
  if (raw.length() == 0) { Serial.println("NVS: no saved state"); return; }
  JsonDocument doc;
  if (deserializeJson(doc, raw)) { Serial.println("NVS: saved state unreadable, ignored"); return; }
  ssid = doc["ssid"] | "";
  pass = doc["pass"] | "";
  tzMode = doc["tzMode"] | "sydney";
  tzOffset = doc["tzOffset"] | 600;
  clock24 = doc["clock24"] | true;
  dispBright = doc["dispBright"] | 220;
  ledBright = doc["ledBright"] | 255;
  nightMode = doc["nightMode"] | "schedule";
  nightStart = doc["nightStart"] | (uint16_t)(22 * 60);
  nightEnd = doc["nightEnd"] | (uint16_t)(7 * 60);
  nightDisp = doc["nightDisp"] | 0;
  nightLed = doc["nightLed"] | 3;
  ldrThreshold = doc["ldrThreshold"] | 120;
  pirEnabled = doc["pirEnabled"] | false;
  wakeSec = doc["wakeSec"] | 30;
  currentId = doc["currentId"] | "";
  deferredId = doc["deferredId"] | "";
  deferredDay = doc["deferredDay"] | 0;
  tasks.clear();
  JsonArray arr = doc["tasks"].as<JsonArray>();
  for (JsonObject o : arr) {
    Task t;
    t.id = o["id"] | makeId();
    t.title = o["title"] | "Task";
    t.due = o["due"] | 0;
    t.doneDay = o["doneDay"] | 0;
    tasks.push_back(t);
  }
  ensureCurrent();
  Serial.printf("NVS: loaded state (Wi-Fi %s, %d reminders)\n",
    ssid.length() ? "saved" : "not set", (int)tasks.size());
}

static void seedDemo() {
  tasks.clear();
  struct Seed { const char* title; uint16_t due; };
  const Seed seeds[] = {
    {"Take meds",     8 * 60},
    {"Pack lunch",    8 * 60 + 30},
    {"Go for a walk", 12 * 60 + 30},
    {"Journal",       21 * 60},
  };
  for (auto& s : seeds) {
    Task t; t.id = makeId(); t.title = s.title; t.due = s.due; t.doneDay = 0;
    tasks.push_back(t);
  }
  deferredId = ""; deferredDay = 0;
  ensureCurrent();
  view = V_NOW;
  saveState();
}

/* ------------------------------------------------------------------ */
/*  Task operations                                                   */
/* ------------------------------------------------------------------ */

static void markDone(const String& id) {
  Task* t = findTask(id);
  if (!t || isDoneToday(*t)) return;
  if (today == 0) today = todayEpochDay();
  t->doneDay = today ? today : 1;
  if (deferredId == id) deferredId = "";
  ensureCurrent();
  view = V_NOW;
  saveState();
}

static void laterTask(const String& id) {
  if (!findTask(id)) return;
  deferredId = id;
  deferredDay = today ? today : 1;
  ensureCurrent();
  view = V_NOW;
  saveState();
}

static void addTask(const String& title, uint16_t due) {
  String t = title;
  t.trim();
  if (t.length() == 0) return;
  if (t.length() > 80) t = t.substring(0, 80);
  if (due > 1439) due = 1439;
  Task task;
  task.id = makeId();
  task.title = t;
  task.due = due;
  task.doneDay = 0;
  tasks.push_back(task);
  ensureCurrent();
  saveState();
}

/* ------------------------------------------------------------------ */
/*  Display                                                           */
/* ------------------------------------------------------------------ */

static String portalUrl() {
  if (apMode) return String("http://") + WiFi.softAPIP().toString();
  return String("http://") + WiFi.localIP().toString();
}

static String wifiQrPayload() {
  // Open network QR for the Yeller setup hotspot.
  return String("WIFI:T:nopass;S:Yeller;;");
}

static void drawTopBar() {
  tft.fillRect(0, 0, 320, 28, C_SUN);
  tft.setTextColor(C_INK, C_SUN);
  tft.setTextDatum(lgfx::textdatum_t::middle_left);
  tft.setFont(&fonts::Font2);
  tft.drawString("YELLER", 10, 14);

  tft.setTextDatum(lgfx::textdatum_t::middle_right);
  tft.drawString(nowClock(), 246, 14);

  // SETUP chip — tapping anywhere on the right of the top bar opens it
  tft.fillRoundRect(254, 4, 58, 20, 6, C_INK);
  tft.setTextColor(C_SUN, C_INK);
  tft.setTextDatum(lgfx::textdatum_t::middle_center);
  tft.drawString("SETUP", 283, 14);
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

static void drawDayBar(int x, int y, int w, int h, int nowMin, int dueMin, uint16_t fill) {
  if (nowMin < 0) nowMin = 0;
  if (nowMin > 1439) nowMin = 1439;
  tft.drawRoundRect(x, y, w, h, h / 2, C_LINE);
  int inner = (int)((w - 4) * (float)nowMin / 1440.0f);
  if (inner > 0) tft.fillRoundRect(x + 2, y + 2, inner, h - 4, h / 2 - 2, fill);
  if (dueMin > 0) {
    int mx = x + 2 + (int)((w - 4) * (float)dueMin / 1440.0f);
    tft.fillRect(mx - 1, y - 3, 2, h + 6, C_INK);
  }
}

static void drawNow() {
  tft.fillRect(0, 56, 320, 184, C_BG);
  Task* c = currentTask();
  if (!c) {
    tft.setTextColor(C_MUTED, C_BG);
    tft.setTextDatum(lgfx::textdatum_t::middle_center);
    tft.setFont(&fonts::Font4);
    tft.drawString("All clear", 160, 108);
    tft.setFont(&fonts::Font2);
    tft.drawString("Nothing left for today.", 160, 138);
    drawButton(90, 170, 140, 40, C_SUN, "Phone page");
    return;
  }

  int nm = nowMinutes();
  if (nm < 0) nm = 0;
  bool late = (c->due > 0 && nm >= (int)c->due);
  bool soon = (c->due > 0 && !late && nm >= (int)c->due - 60);
  int left = openTodayCount();

  // title
  tft.setTextColor(C_INK, C_BG);
  tft.setTextDatum(lgfx::textdatum_t::top_left);
  tft.setFont(&fonts::Font4);
  String title = c->title;
  if (title.length() > 22) title = title.substring(0, 21) + "...";
  tft.drawString(title, 14, 64);

  if (c->due > 0) {
    // due time, big
    tft.setTextDatum(lgfx::textdatum_t::top_left);
    tft.setTextColor(late ? C_RED : C_INK, C_BG);
    tft.setFont(&fonts::Font7);
    tft.drawString(fmtHHMM(c->due), 14, 88);

    // status line
    tft.setFont(&fonts::Font2);
    tft.setTextColor(late ? C_RED : (soon ? C_SUNDEEP : C_MUTED), C_BG);
    String line;
    if (late)       line = "Late by " + fmtSpan(nm - (int)c->due);
    else if (soon)  line = "Due in " + fmtSpan((int)c->due - nm);
    else            line = "Due in " + fmtSpan((int)c->due - nm);
    line += "  ·  " + String(left) + (left == 1 ? " left" : " left");
    tft.drawString(line, 14, 144);

    drawDayBar(14, 162, 292, 10, nm, c->due, late ? C_RED : (soon ? C_SUNDEEP : C_GREEN));
  } else {
    tft.setTextDatum(lgfx::textdatum_t::top_left);
    tft.setTextColor(C_INK, C_BG);
    tft.setFont(&fonts::Font4);
    tft.drawString("ANY TIME", 14, 96);
    tft.setFont(&fonts::Font2);
    tft.setTextColor(C_MUTED, C_BG);
    tft.drawString(String(left) + " left today", 14, 144);
    drawDayBar(14, 162, 292, 10, nm, 0, C_SUN);
  }

  // buttons
  drawButton(10, 182, 148, 44, C_GREEN, "Done", C_WHITE);
  drawButton(166, 182, 144, 44, C_SUN, "Later");
}

static void drawList(bool doneList) {
  tft.fillRect(0, 56, 320, 184, C_BG);
  std::vector<Task*> list;
  for (auto& t : tasks) {
    if (doneList ? isDoneToday(t) : !isDoneToday(t)) {
      if (!doneList && isDeferred(t)) continue;
      list.push_back(&t);
    }
  }
  std::sort(list.begin(), list.end(), [](Task* a, Task* b) {
    uint16_t da = a->due ? a->due : 1440;
    uint16_t db = b->due ? b->due : 1440;
    return da < db;
  });

  tft.setTextDatum(lgfx::textdatum_t::top_left);
  tft.setFont(&fonts::Font2);
  int y = 68;
  int shown = 0;
  for (Task* t : list) {
    if (y > 198) { tft.setTextColor(C_MUTED, C_BG); tft.drawString("...", 14, y); break; }
    bool cur = (!doneList && t->id == currentId);
    if (cur) tft.fillRoundRect(8, y - 4, 304, 24, 6, 0xFFEF);
    uint16_t bg = cur ? 0xFFEF : C_BG;
    tft.setTextColor(doneList ? C_MUTED : C_INK, bg);
    String time = t->due ? fmtHHMM(t->due) : String("any");
    String line = time + "  " + t->title;
    if (line.length() > 29) line = line.substring(0, 28) + "...";
    tft.drawString(line, 14, y);
    y += 28;
    shown++;
  }
  if (shown == 0) {
    tft.setTextColor(C_MUTED, C_BG);
    tft.setTextDatum(lgfx::textdatum_t::middle_center);
    tft.drawString(doneList ? "Nothing done yet today." : "No reminders left today.", 160, 130);
  }
  if (!doneList) {
    tft.setTextColor(C_MUTED, C_BG);
    tft.setTextDatum(lgfx::textdatum_t::bottom_left);
    tft.drawString("Tap SETUP for the phone page.", 10, 236);
  }
}

static void drawConnect() {
  tft.fillRect(0, 56, 320, 184, C_BG);
  String url = portalUrl();
  bool showWifiQr = apMode && connectQr;
  String payload = showWifiQr ? wifiQrPayload() : url;
  const char* heading = showWifiQr ? "Join Yeller Wi-Fi" : (apMode ? "Scan for setup page" : "Scan to add reminders");

  tft.setTextColor(C_MUTED, C_BG);
  tft.setTextDatum(lgfx::textdatum_t::middle_center);
  tft.setFont(&fonts::Font2);
  tft.drawString(heading, 160, 66);

  const int MAXV = 6;
  uint8_t qrcode[qrcodegen_BUFFER_LEN_FOR_VERSION(MAXV)];
  uint8_t temp[qrcodegen_BUFFER_LEN_FOR_VERSION(MAXV)];
  bool ok = qrcodegen_encodeText(payload.c_str(), temp, qrcode, qrcodegen_Ecc_MEDIUM,
                                 1, MAXV, qrcodegen_Mask_AUTO, true);
  if (ok) {
    int size = qrcodegen_getSize(qrcode);
    int scale = 4;
    while (size * scale > 108 && scale > 2) scale--;
    int px = size * scale;
    int left = (320 - px) / 2;
    int top = 72;
    tft.fillRect(left - 4, top - 4, px + 8, px + 8, C_WHITE);
    for (int yy = 0; yy < size; yy++) {
      for (int xx = 0; xx < size; xx++) {
        if (qrcodegen_getModule(qrcode, xx, yy)) {
          tft.fillRect(left + xx * scale, top + yy * scale, scale, scale, C_INK);
        }
      }
    }
    tft.setTextColor(C_INK, C_BG);
    tft.setTextDatum(lgfx::textdatum_t::middle_center);
    if (showWifiQr) {
      tft.drawString("Wi-Fi: Yeller (open)", 160, 186);
      tft.setTextColor(C_MUTED, C_BG);
      tft.drawString("Then open " + url, 160, 200);
    } else {
      tft.drawString(url, 160, 190);
      if (apMode) {
        tft.setTextColor(C_MUTED, C_BG);
        tft.drawString("Not on home Wi-Fi yet", 160, 204);
      }
    }
  } else {
    tft.setTextColor(C_RED, C_BG);
    tft.setTextDatum(lgfx::textdatum_t::middle_center);
    tft.drawString(payload, 160, 140);
  }

  if (apMode) {
    drawButton(14, 210, 96, 26, showWifiQr ? C_SUN : 0xEF5D, "Join WiFi");
    drawButton(118, 210, 88, 26, showWifiQr ? 0xEF5D : C_SUN, "Page URL");
    drawButton(214, 210, 92, 26, C_BG, "Back");
  } else {
    drawButton(110, 210, 100, 26, C_SUN, "Back");
  }
}

static void render() {
  tft.startWrite();
  drawTopBar();
  drawTabs();
  if (view == V_NOW) drawNow();
  else if (view == V_TODAY) drawList(false);
  else if (view == V_DONE) drawList(true);
  else drawConnect();

  if (toastMsg.length() && (int32_t)(millis() - toastUntil) < 0) {
    tft.fillRoundRect(40, 100, 240, 36, 8, C_INK);
    tft.setTextColor(C_SUN, C_INK);
    tft.setTextDatum(lgfx::textdatum_t::middle_center);
    tft.setFont(&fonts::Font2);
    tft.drawString(toastMsg, 160, 118);
  }
  tft.endWrite();
}

static void ledWrite(uint8_t pin, bool on, uint8_t level) {
  // active-low RGB LED; PWM for brightness (255=max, 0=off)
  if (!on || level == 0) { analogWrite(pin, 255); return; }
  if (level >= 255) { analogWrite(pin, 0); return; }
  analogWrite(pin, 255 - level);
}

static void updateLed() {
  Task* c = currentTask();
  LedState s = LED_IDLE;
  if (c) {
    int nm = nowMinutes();
    if (nm < 0) nm = 0;
    if (c->due > 0 && nm >= (int)c->due) s = LED_OVER;
    else if (c->due > 0 && nm >= (int)c->due - 60) s = LED_SOON;
    else s = LED_OK;
  }
  uint8_t level = (isNight() && millis() > wakeUntil) ? nightLed : ledBright;
  if (s == ledDrawn && level == ledLevelDrawn) return;
  ledDrawn = s;
  ledLevelDrawn = level;
  bool r=false,g=false,b=false;
  switch (s) {
    case LED_OK:   g=true; break;                 // green
    case LED_SOON: r=true; g=true; break;         // amber
    case LED_OVER: r=true; break;                 // red
    default:       r=true; g=true; b=true; break; // white/idle
  }
  ledWrite(PIN_LED_R, r, level);
  ledWrite(PIN_LED_G, g, level);
  ledWrite(PIN_LED_B, b, level);
}

/* ------------------------------------------------------------------ */
/*  Touch                                                             */
/* ------------------------------------------------------------------ */

static bool inRect(int16_t x, int16_t y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void wakeDisplay(uint32_t ms = 0) {
  if (ms == 0) ms = (uint32_t)wakeSec * 1000UL;
  wakeUntil = millis() + ms;
  applyDisplay();
  ledDrawn = (LedState)-1;
  updateLed();
}

static void handleTouch(int16_t x, int16_t y) {
  // Any touch wakes the screen/LED from night mode.
  // First touch while dimmed/off only wakes (avoids accidental button presses).
  if (isNight() && millis() > wakeUntil) {
    wakeDisplay();
    return;
  } else if (isNight()) {
    wakeDisplay();
  }

  // top bar: SETUP chip (or anywhere right of the clock)
  if (y < 28) {
    if (x >= 250) {
      view = (view == V_CONNECT) ? V_NOW : V_CONNECT;
      render();
    }
    return;
  }

  // tabs
  if (y >= 28 && y < 56) {
    int idx = x / 106;
    if (idx < 0) idx = 0; if (idx > 2) idx = 2;
    view = (View)idx;
    render();
    return;
  }

  if (view == V_CONNECT) {
    if (apMode) {
      if (inRect(x, y, 14, 210, 96, 26)) { connectQr = true; render(); return; }
      if (inRect(x, y, 118, 210, 88, 26)) { connectQr = false; render(); return; }
      if (inRect(x, y, 214, 210, 92, 26)) { view = V_NOW; render(); return; }
    } else {
      if (inRect(x, y, 110, 210, 100, 26)) { view = V_NOW; render(); }
    }
    return;
  }

  if (view != V_NOW) return;
  Task* c = currentTask();
  if (!c) {
    if (inRect(x, y, 90, 170, 140, 40)) { view = V_CONNECT; render(); }
    return;
  }
  if (inRect(x, y, 10, 186, 148, 44)) {
    String name = c->title;
    markDone(c->id);
    toast("Done: " + name, 1200);
    render();
  } else if (inRect(x, y, 166, 186, 144, 44)) {
    laterTask(c->id);
    toast("Not now", 900);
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
  doc["wifi"] = (WiFi.status() == WL_CONNECTED) ? "connected" : (apMode ? "AP" : "off");
  doc["ssid"] = (WiFi.status() == WL_CONNECTED) ? WiFi.SSID() : ssid;
  doc["ip"] = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
  doc["apMode"] = apMode;
  doc["clock"] = nowClock();
  doc["now"] = nowMinutes();
  doc["today"] = today;
  doc["currentId"] = currentId;
  doc["doneCount"] = doneTodayCount();
  doc["tzMode"] = tzMode;
  doc["tzOffset"] = tzOffset;
  doc["tzLabel"] = tzLabel();
  doc["clock24"] = clock24;
  doc["dispBright"] = dispBright;
  doc["ledBright"] = ledBright;
  doc["nightMode"] = nightMode;
  doc["nightStart"] = nightStart;
  doc["nightEnd"] = nightEnd;
  doc["nightDisp"] = nightDisp;
  doc["nightLed"] = nightLed;
  doc["ldrThreshold"] = ldrThreshold;
  doc["ldrRaw"] = ldrRaw;
  doc["ldrDark"] = ldrDark;
  doc["isNight"] = isNight();
  doc["pirEnabled"] = pirEnabled;
  doc["wakeSec"] = wakeSec;
  JsonArray arr = doc["tasks"].to<JsonArray>();
  for (auto& t : tasks) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = t.id;
    o["title"] = t.title;
    o["due"] = t.due;
    o["doneToday"] = isDoneToday(t);
  }
  String out; serializeJson(doc, out); return out;
}

static void handleRoot() {
  server.send_P(200, "text/html; charset=utf-8", PORTAL_HTML);
}
static void handleState() { sendJson(stateJson()); }
static void handleHealth() { sendJson(String("{\"ok\":true,\"version\":\"") + YELLER_VERSION + "\"}"); }

static void handleDebugPage() {
  server.send_P(200, "text/html; charset=utf-8", DEBUG_HTML);
}

static void handleDebug() {
  JsonDocument doc;
  doc["version"] = YELLER_VERSION;
  doc["uptimeSec"] = millis() / 1000;
  doc["freeHeap"] = ESP.getFreeHeap();
  doc["wifi"] = (WiFi.status() == WL_CONNECTED) ? "connected" : (apMode ? "AP" : "off");
  doc["ssid"] = (WiFi.status() == WL_CONNECTED) ? WiFi.SSID() : ssid;
  doc["ip"] = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
  doc["apMode"] = apMode;
  doc["clock"] = nowClock();
  doc["ldrPin"] = PIN_LDR;
  doc["ldrRaw"] = analogRead(PIN_LDR);
  doc["ldrSmooth"] = ldrRaw;
  doc["ldrThreshold"] = ldrThreshold;
  doc["ldrDark"] = ldrDark;
  doc["nightMode"] = nightMode;
  doc["isNight"] = isNight();
  doc["wakeRemainingSec"] = wakeRemaining();
  doc["dispBright"] = dispBright;
  doc["nightDisp"] = nightDisp;
  doc["displayOff"] = displayOff;
  doc["pirPin"] = PIN_PIR;
  doc["pirEnabled"] = pirEnabled;
  doc["pirState"] = (pirRaw == HIGH) ? "HIGH" : "LOW";
  doc["wakeSec"] = wakeSec;
  String out; serializeJson(doc, out); sendJson(out);
}

static void handleAdd() {
  String title = server.arg("title");
  uint16_t due = (uint16_t) constrain(server.arg("due").toInt(), 0, 1439);
  addTask(title, due);
  updateLed();
  render();
  sendJson(stateJson());
}

static void handleDone() {
  String id = server.arg("id");
  if (id.length()) {
    Task* t = findTask(id);
    String name = t ? t->title : String("");
    markDone(id);
    if (name.length()) toast("Done: " + name, 1000);
  }
  updateLed();
  render();
  sendJson(stateJson());
}

static void handleLater() {
  String id = server.arg("id");
  if (id.length()) laterTask(id);
  updateLed();
  render();
  sendJson(stateJson());
}

static void handleReset() { seedDemo(); updateLed(); render(); sendJson(stateJson()); }
static void handleReboot() { sendOk(); rebootAt = millis() + 600; }

static void handleSettings() {
  if (server.hasArg("ssid")) { ssid = server.arg("ssid"); ssid.trim(); }
  if (server.hasArg("pass")) { pass = server.arg("pass"); }
  if (server.hasArg("tzMode")) {
    String m = server.arg("tzMode");
    if (m == "sydney" || m == "utc" || m == "manual") tzMode = m;
  }
  if (server.hasArg("tzOffset")) {
    int off = server.arg("tzOffset").toInt();
    if (off >= -720 && off <= 840) tzOffset = off;
  }
  if (server.hasArg("clock24")) clock24 = server.arg("clock24") == "1" || server.arg("clock24") == "true";
  if (server.hasArg("dispBright")) dispBright = (uint8_t) constrain(server.arg("dispBright").toInt(), 0, 255);
  if (server.hasArg("ledBright"))  ledBright  = (uint8_t) constrain(server.arg("ledBright").toInt(), 0, 255);
  if (server.hasArg("nightMode")) {
    String m = server.arg("nightMode");
    if (m == "off" || m == "schedule" || m == "ldr") nightMode = m;
  }
  if (server.hasArg("nightStart")) nightStart = (uint16_t) constrain(server.arg("nightStart").toInt(), 0, 1439);
  if (server.hasArg("nightEnd"))   nightEnd   = (uint16_t) constrain(server.arg("nightEnd").toInt(), 0, 1439);
  if (server.hasArg("nightDisp"))  nightDisp  = (uint8_t) constrain(server.arg("nightDisp").toInt(), 0, 255);
  if (server.hasArg("nightLed"))   nightLed   = (uint8_t) constrain(server.arg("nightLed").toInt(), 0, 255);
  if (server.hasArg("ldrThreshold")) ldrThreshold = (uint16_t) constrain(server.arg("ldrThreshold").toInt(), 0, 4095);
  if (server.hasArg("pirEnabled")) pirEnabled = server.arg("pirEnabled") == "1" || server.arg("pirEnabled") == "true";
  if (server.hasArg("wakeSec")) wakeSec = (uint16_t) constrain(server.arg("wakeSec").toInt(), 5, 600);
  applyTimezone();
  saveState();
  Serial.printf("SET: saved ldrThr=%d pir=%s wake=%lus tz=%s\n",
    ldrThreshold, pirEnabled ? "on" : "off", (unsigned long)wakeSec, tzLabel().c_str());
  ledDrawn = (LedState)-1; // force LED refresh
  applyDisplay();
  updateLed();
  render();
  sendJson(stateJson());
}

static void handleScan() {
  // Ensure STA is active for scanning; keep AP running in setup mode.
  if (apMode) WiFi.mode(WIFI_AP_STA);
  int n = WiFi.scanNetworks(/*async=*/false, /*hidden=*/false);
  JsonDocument doc;
  JsonArray arr = doc["networks"].to<JsonArray>();
  if (n > 0) {
    // simple de-dupe by SSID, keep strongest
    for (int i = 0; i < n && arr.size() < 20; i++) {
      String name = WiFi.SSID(i);
      if (name.length() == 0) continue;
      bool seen = false;
      for (JsonObject o : arr) { if (String((const char*)o["ssid"]) == name) { seen = true; break; } }
      if (seen) continue;
      JsonObject o = arr.add<JsonObject>();
      o["ssid"] = name;
      o["rssi"] = WiFi.RSSI(i);
      o["secure"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    }
  }
  doc["count"] = (n < 0) ? 0 : n;
  WiFi.scanDelete();
  String out; serializeJson(doc, out);
  sendJson(out);
}

static void startWeb() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/health", HTTP_GET, handleHealth);
  server.on("/debug", HTTP_GET, handleDebugPage);
  server.on("/api/debug", HTTP_GET, handleDebug);
  server.on("/api/scan", HTTP_GET, handleScan);
  server.on("/api/add", HTTP_POST, handleAdd);
  server.on("/api/done", HTTP_POST, handleDone);
  server.on("/api/later", HTTP_POST, handleLater);
  server.on("/api/reset", HTTP_POST, handleReset);
  server.on("/api/settings", HTTP_POST, handleSettings);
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
  WiFi.mode(WIFI_AP_STA); // AP+STA so the setup page can scan for home networks
  WiFi.softAP("Yeller");
  apMode = true;
  dns.start(53, "*", WiFi.softAPIP());
  Serial.printf("Wi-Fi: AP mode 'Yeller' at %s\n", WiFi.softAPIP().toString().c_str());
}

static void connectWifi() {
  if (ssid.length() == 0) { Serial.println("Wi-Fi: no saved network"); startAp(); return; }
  Serial.printf("Wi-Fi: connecting to '%s'...\n", ssid.c_str());
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), pass.c_str());
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 12000) {
    delay(250);
  }
  if (WiFi.status() == WL_CONNECTED) {
    apMode = false;
    MDNS.begin("yeller");
    // configTime() resets TZ to UTC; re-apply the selected timezone after.
    configTime(0, 0, "pool.ntp.org", "time.nist.gov");
    applyTimezone();
    Serial.printf("Wi-Fi: connected, IP %s\n", WiFi.localIP().toString().c_str());
  } else {
    Serial.printf("Wi-Fi: failed to connect to '%s', falling back to AP\n", ssid.c_str());
    startAp();
  }
}

/* ------------------------------------------------------------------ */
/*  Setup / loop                                                      */
/* ------------------------------------------------------------------ */

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.printf("\nYeller v%s — LDR GPIO%d, PIR GPIO%d\n", YELLER_VERSION, PIN_LDR, PIN_PIR);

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
  tft.drawString("where you'll see it", 160, 130);

  prefs.begin("yeller", false);
  loadState();
  if (tasks.empty()) {
    seedDemo();
  }
  applyTimezone();
  ensureCurrent();

  connectWifi();
  startWeb();
  today = todayEpochDay();
  analogSetAttenuation(ADC_11db); // LDR on GPIO34
  pinMode(PIN_LDR, INPUT);
  pinMode(PIN_PIR, INPUT);
  readLdr();
  applyDisplay();
  ensureCurrent();
  updateLed();
  render();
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

  // optional PIR motion wake (IO22, HIGH on motion); also polled for debug
  static int lastPirSeen = LOW;
  static uint32_t lastPirWakeLog = 0;
  int pirNow = digitalRead(PIN_PIR);
  if (pirNow != lastPirSeen) {
    lastPirSeen = pirNow;
    Serial.printf("PIR: IO22 %s\n", pirNow == HIGH ? "HIGH (motion)" : "LOW");
  }
  pirRaw = pirNow;
  if (pirEnabled && pirRaw == HIGH) {
    uint32_t ms = (uint32_t)wakeSec * 1000UL;
    if (isNight() && millis() > wakeUntil) wakeDisplay(ms);
    else wakeUntil = millis() + ms;
    if (millis() - lastPirWakeLog >= 1000) {
      lastPirWakeLog = millis();
      Serial.printf("PIR: wake held %lus\n", (unsigned long)wakeSec);
    }
  }

  // 1s tick
  uint32_t now = millis();
  if (now - lastTick >= 1000) {
    lastTick += 1000;
    if ((int32_t)(now - lastTick) > 2000) lastTick = now; // catch up after stall

    // LDR read (throttled) so the debug page is useful in any night mode
    if (now - lastLdr >= 2000) {
      lastLdr = now;
      bool wasDark = ldrDark;
      readLdr();
      if (ldrDark != wasDark) {
        Serial.printf("LDR: dark=%s raw=%d threshold=%d\n", ldrDark ? "Y" : "N", ldrRaw, ldrThreshold);
        applyDisplay(); ledDrawn = (LedState)-1; updateLed();
      }
    }
    if (now - lastDebug >= 2000) { lastDebug = now; debugLine(); }
    applyDisplay();
    // refresh LED for night/wake transitions
    ledDrawn = (LedState)-1;
    updateLed();

    uint32_t d = todayEpochDay();
    if (d != today) {
      today = d;
      if (today != 0) { deferredId = ""; deferredDay = 0; }
      ensureCurrent();
      ledDrawn = (LedState)-1;
      updateLed();
      if (!displayOff) render();
    }

    // once a minute: refresh clock, current pick and overdue colours
    static int lastMin = -1;
    struct tm t;
    if (getLocalTime(&t, 0)) {
      if (t.tm_min != lastMin) {
        lastMin = t.tm_min;
        ensureCurrent();
        ledDrawn = (LedState)-1;
        updateLed();
        if (!displayOff) {
          if (view == V_NOW || view == V_TODAY) render();
          else drawTopBar();
        }
      }
    } else {
      updateLed();
    }
  }

  // periodic save (NVS wear friendly)
  if (now - lastSave > 600000) {
    saveState();
  }

  // toast expiry redraw
  static bool toastWas = false;
  bool toastOn = toastMsg.length() && (int32_t)(millis() - toastUntil) < 0;
  if (toastWas && !toastOn) { toastMsg = ""; render(); }
  toastWas = toastOn;

  delay(10);
}
