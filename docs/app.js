/* Yeller demo — runs entirely in the browser, mirrors the device UI. */
(() => {
  const $ = (s) => document.querySelector(s);
  const $$ = (s) => Array.from(document.querySelectorAll(s));

  const STORAGE = "yeller-demo-v2";
  const DEFAULTS = [
    { title: "Take meds", due: 8 * 60 },
    { title: "Pack lunch", due: 8 * 60 + 30 },
    { title: "Go for a walk", due: 12 * 60 + 30 },
    { title: "Journal", due: 21 * 60 },
  ];

  let tasks = [];
  let deferredId = "";
  let deferredDay = "";
  let view = "now"; // now | today | done | connect
  let qrMode = "url"; // url | wifi

  function uid() { return "t" + Math.random().toString(36).slice(2, 9); }
  function dayStr(d = new Date()) {
    return d.getFullYear() + "-" + String(d.getMonth() + 1).padStart(2, "0") + "-" + String(d.getDate()).padStart(2, "0");
  }
  function today() { return dayStr(); }
  function nowMinutes() { const d = new Date(); return d.getHours() * 60 + d.getMinutes(); }
  function hhmm(m) {
    m = Math.max(0, Math.floor(m));
    return String(Math.floor(m / 60)).padStart(2, "0") + ":" + String(m % 60).padStart(2, "0");
  }
  function fmtSpan(mins) {
    mins = Math.abs(mins);
    const h = Math.floor(mins / 60), m = mins % 60;
    if (h && m) return h + "h " + String(m).padStart(2, "0") + "m";
    if (h) return h + "h";
    return m + "m";
  }
  function esc(s) { return String(s).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c])); }

  function save() {
    try { localStorage.setItem(STORAGE, JSON.stringify({ tasks, deferredId, deferredDay })); } catch (e) {}
  }
  function load() {
    try {
      const raw = localStorage.getItem(STORAGE);
      if (!raw) return false;
      const d = JSON.parse(raw);
      if (!Array.isArray(d.tasks) || !d.tasks.length) return false;
      tasks = d.tasks.map(t => ({
        id: t.id || uid(),
        title: String(t.title || "Reminder").slice(0, 80),
        due: Math.max(0, Math.min(1439, +t.due || 0)),
        doneDay: typeof t.doneDay === "string" ? t.doneDay : ""
      }));
      deferredId = typeof d.deferredId === "string" ? d.deferredId : "";
      deferredDay = typeof d.deferredDay === "string" ? d.deferredDay : "";
      return true;
    } catch (e) { return false; }
  }
  function seedTasks() {
    tasks = DEFAULTS.map(t => ({ id: uid(), title: t.title, due: t.due, doneDay: "" }));
    deferredId = ""; deferredDay = "";
  }
  function reset() {
    seedTasks();
    view = "now";
    save(); render(); toast("Back to the demo list.");
  }

  function isDoneToday(t) { return !!t.doneDay && t.doneDay === today(); }
  function isDeferred(t) { return !!deferredId && t.id === deferredId && deferredDay === today(); }
  function doneTodayCount() { return tasks.filter(isDoneToday).length; }
  function openTodayCount() { return tasks.filter(t => !isDoneToday(t)).length; }

  function pickCurrent() {
    const nm = nowMinutes();
    const open = tasks.filter(t => !isDoneToday(t) && !isDeferred(t));
    const overdue = open.filter(t => t.due > 0 && t.due <= nm).sort((a, b) => a.due - b.due);
    if (overdue.length) return overdue[0];
    const upcoming = open.filter(t => t.due > nm).sort((a, b) => a.due - b.due);
    if (upcoming.length) return upcoming[0];
    return open.find(t => t.due === 0) || null;
  }

  let toastTimer = null;
  function toast(msg) {
    const el = $("#screenToast");
    el.textContent = msg;
    el.classList.add("is-show");
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => el.classList.remove("is-show"), 1600);
  }

  function confetti() {
    const host = $("#demoScreen");
    const c = document.createElement("canvas");
    c.width = host.clientWidth; c.height = host.clientHeight;
    c.style.cssText = "position:absolute;inset:0;width:100%;height:100%;pointer-events:none;z-index:5";
    host.appendChild(c);
    const ctx = c.getContext("2d");
    const parts = Array.from({ length: 40 }, () => ({
      x: c.width * (0.2 + Math.random() * 0.6), y: c.height * 0.45,
      vx: (Math.random() - 0.5) * 5, vy: -Math.random() * 5 - 2,
      g: 0.18 + Math.random() * 0.1, s: 4 + Math.random() * 5,
      r: Math.random() * Math.PI, vr: (Math.random() - 0.5) * 0.2,
      col: ["#ffd23f", "#f0a800", "#4aa06a", "#5a8fc7", "#e07a5a"][Math.floor(Math.random() * 5)]
    }));
    let frame = 0;
    function step() {
      ctx.clearRect(0, 0, c.width, c.height);
      parts.forEach(p => {
        p.vy += p.g; p.x += p.vx; p.y += p.vy; p.r += p.vr;
        ctx.save(); ctx.translate(p.x, p.y); ctx.rotate(p.r);
        ctx.fillStyle = p.col; ctx.fillRect(-p.s / 2, -p.s / 2, p.s, p.s * 0.6); ctx.restore();
      });
      if (++frame < 70) requestAnimationFrame(step); else c.remove();
    }
    requestAnimationFrame(step);
  }

  function render() {
    const nm = nowMinutes();
    const c = pickCurrent();
    const done = tasks.filter(isDoneToday);
    const open = tasks.filter(t => !isDoneToday(t) && !isDeferred(t))
      .sort((a, b) => (a.due || 1440) - (b.due || 1440));

    // tabs
    $$(".screen-ui__tab[data-view]").forEach(btn => {
      const on = btn.dataset.view === view;
      btn.classList.toggle("is-active", on);
      btn.setAttribute("aria-selected", on ? "true" : "false");
    });
    $("#doneCount").textContent = String(done.length);
    $("#viewNow").hidden = view !== "now";
    $("#viewToday").hidden = view !== "today";
    $("#viewDone").hidden = view !== "done";
    $("#viewConnect").hidden = view !== "connect";

    // now view
    const timerEl = $("#nowTimer");
    const fillEl = $("#nowFill");
    const markerEl = $("#nowMarker");
    if (c) {
      const late = c.due > 0 && nm >= c.due;
      const soon = c.due > 0 && !late && nm >= c.due - 60;
      $("#nowLabel").textContent = late ? "Overdue" : (soon ? "Coming up" : "Next up");
      $("#nowTask").textContent = c.title;
      timerEl.textContent = c.due ? hhmm(c.due) : "ANY TIME";
      timerEl.style.color = late ? "#c4503a" : (soon ? "#b77b00" : "#1a1815");
      if (c.due) {
        $("#nowStatus").textContent = late ? ("Late by " + fmtSpan(nm - c.due)) : ("Due in " + fmtSpan(c.due - nm));
        markerEl.hidden = false;
        markerEl.style.left = Math.min(100, (c.due / 1440) * 100) + "%";
      } else {
        $("#nowStatus").textContent = "Any time today";
        markerEl.hidden = true;
      }
      fillEl.style.width = Math.min(100, (nm / 1440) * 100) + "%";
      fillEl.style.background = late
        ? "linear-gradient(90deg,#e07a5a,#d0614a)"
        : (soon ? "linear-gradient(90deg,#f0c040,#e8a900)" : "linear-gradient(90deg,#7bc67e,#9fd86a)");
      const left = openTodayCount();
      $("#nowLeft").textContent = left + " left today";
      $("#btnDone").disabled = false;
      $("#btnLater").disabled = false;
    } else {
      $("#nowLabel").textContent = "All clear";
      $("#nowTask").textContent = "Nothing left today";
      timerEl.textContent = "--:--";
      timerEl.style.color = "#8a847a";
      fillEl.style.width = "100%";
      fillEl.style.background = "linear-gradient(90deg,#cfc7b4,#ded7c6)";
      markerEl.hidden = true;
      $("#nowStatus").textContent = "Done for today";
      $("#nowLeft").textContent = done.length + " done today";
      $("#btnDone").disabled = true;
      $("#btnLater").disabled = true;
    }

    // today list
    const tl = $("#todayList");
    tl.innerHTML = "";
    open.forEach(t => {
      const li = document.createElement("li");
      const cur = c && t.id === c.id;
      if (cur) li.className = "is-current";
      li.innerHTML = '<span class="screen-list__dot" aria-hidden="true"></span><span class="screen-list__name">' + esc(t.title) + '</span><span class="screen-list__time">' + (t.due ? hhmm(t.due) : "any") + '</span>';
      tl.appendChild(li);
    });
    if (!open.length) tl.innerHTML = '<li><span class="screen-list__name" style="color:#8a847a">Nothing left. Nice.</span></li>';

    // done list
    const dl = $("#doneList");
    dl.innerHTML = "";
    done.forEach(t => {
      const li = document.createElement("li");
      li.innerHTML = '<span class="screen-list__check" aria-hidden="true">&#10003;</span><span class="screen-list__name">' + esc(t.title) + '</span><span class="screen-list__time">' + (t.due ? hhmm(t.due) : "any") + '</span>';
      dl.appendChild(li);
    });
    $("#doneEmpty").style.display = done.length ? "none" : "block";

    // connect view
    const ap = $("#demoApMode") ? $("#demoApMode").checked : false;
    const heading = $("#connectHeading");
    const note = $("#connectNote");
    const url = $("#demoUrl");
    const toggles = $("#qrToggles");
    if (ap) {
      if (heading) heading.textContent = qrMode === "wifi" ? "Join Yeller Wi-Fi" : "Scan for setup page";
      if (url) url.textContent = qrMode === "wifi" ? "Wi-Fi: Yeller (open)" : "http://192.168.4.1";
      if (note) note.textContent = qrMode === "wifi" ? "Scan to join the Yeller hotspot, then open the setup page." : "Not on home Wi-Fi yet. Use Join Wi-Fi QR if needed.";
      if (toggles) toggles.style.display = "flex";
    } else {
      if (heading) heading.textContent = "Scan to add reminders";
      if (url) url.textContent = "http://yeller.local";
      if (note) note.textContent = "On the real screen this is a scannable QR code for the phone page.";
      if (toggles) toggles.style.display = "none";
    }
    const join = $("#btnQrJoin"); const page = $("#btnQrPage");
    if (join) join.classList.toggle("is-active", qrMode === "wifi");
    if (page) page.classList.toggle("is-active", qrMode !== "wifi");

    // side list
    const list = $("#taskList");
    list.innerHTML = "";
    tasks.slice().sort((a, b) => (a.due || 1440) - (b.due || 1440)).forEach(t => {
      const doneToday = isDoneToday(t);
      const cur = c && t.id === c.id && !doneToday;
      const meta = doneToday ? "done today" : (isDeferred(t) ? "later" : (t.due ? hhmm(t.due) : "any time"));
      const li = document.createElement("li");
      li.innerHTML = '<span class="task-list__name' + (doneToday ? ' is-done' : '') + '">' + esc(t.title) + '</span>'
        + '<span class="task-list__meta">' + meta + '</span>'
        + (!doneToday ? ' <button class="task-list__btn' + (cur ? ' task-list__btn--pick' : '') + '" data-later="' + esc(t.id) + '">Later</button>' : '')
        + (!doneToday ? ' <button class="task-list__btn" data-done="' + esc(t.id) + '">Done</button>' : '');
      list.appendChild(li);
    });
  }

  function markDone(id) {
    const t = tasks.find(x => x.id === id && !isDoneToday(x));
    if (!t) return;
    t.doneDay = today();
    if (deferredId === id) { deferredId = ""; deferredDay = ""; }
    view = "now";
    save(); render(); confetti(); toast("Done: " + t.title);
  }
  function markLater(id) {
    const t = tasks.find(x => x.id === id && !isDoneToday(x));
    if (!t) return;
    deferredId = id; deferredDay = today();
    view = "now";
    save(); render(); toast("Not now");
  }
  function addTask(title, due) {
    title = title.trim();
    if (!title) return;
    tasks.push({ id: uid(), title: title.slice(0, 80), due: Math.max(0, Math.min(1439, due || 0)), doneDay: "" });
    save(); render(); toast("Added.");
  }
  function parseMinutes(v) {
    const p = String(v || "").split(":");
    if (p.length !== 2) return 0;
    return (parseInt(p[0], 10) || 0) * 60 + (parseInt(p[1], 10) || 0);
  }

  function bind() {
    const toggle = $("#navToggle");
    const nav = $("#siteNav");
    toggle.addEventListener("click", () => {
      const open = nav.classList.toggle("is-open");
      toggle.setAttribute("aria-expanded", open ? "true" : "false");
    });
    nav.querySelectorAll("a").forEach(a => a.addEventListener("click", () => {
      nav.classList.remove("is-open"); toggle.setAttribute("aria-expanded", "false");
    }));

    $$(".screen-ui__tab[data-view]").forEach(btn => btn.addEventListener("click", () => { view = btn.dataset.view; render(); }));
    const setQr = (m) => { qrMode = m; render(); };
    $("#btnSetup").addEventListener("click", () => { view = view === "connect" ? "now" : "connect"; render(); });
    $("#btnShowSetup").addEventListener("click", () => { view = "connect"; render(); });
    $("#btnConnectBack").addEventListener("click", () => { view = "now"; render(); });
    const qj=$("#btnQrJoin"), qp=$("#btnQrPage"), ap=$("#demoApMode");
    if(qj) qj.addEventListener("click", ()=>setQr("wifi"));
    if(qp) qp.addEventListener("click", ()=>setQr("url"));
    if(ap) ap.addEventListener("change", ()=>render());

    $("#btnDone").addEventListener("click", () => { const c = pickCurrent(); if (c) markDone(c.id); });
    $("#btnLater").addEventListener("click", () => { const c = pickCurrent(); if (c) markLater(c.id); });
    $("#btnReset").addEventListener("click", reset);

    $("#addForm").addEventListener("submit", (e) => {
      e.preventDefault();
      const inp = $("#taskInput");
      const title = inp.value.trim();
      if (!title) return;
      addTask(title, parseMinutes($("#taskTime").value));
      inp.value = ""; $("#taskTime").value = "";
    });

    $("#taskList").addEventListener("click", (e) => {
      const d = e.target.closest("[data-done]");
      const l = e.target.closest("[data-later]");
      if (d) markDone(d.dataset.done);
      else if (l) markLater(l.dataset.later);
    });

    $("#btnCopyFeedback").addEventListener("click", async () => {
      const text = $("#feedbackText").value.trim();
      if (!text) { $("#feedbackHint").textContent = "Write a note first, then copy it."; return; }
      try { await navigator.clipboard.writeText(text); $("#feedbackHint").textContent = "Copied. You can paste it into an email or a message."; }
      catch (e) { $("#feedbackHint").textContent = "Could not copy automatically — please select the text and copy it."; }
    });
    $("#feedbackText").addEventListener("input", () => {
      const t = $("#feedbackText").value;
      const subject = encodeURIComponent("Yeller feedback");
      const body = encodeURIComponent(t);
      $("#btnEmailFeedback").href = "mailto:?subject=" + subject + "&body=" + body;
      $("#ghIssueLink").href = "https://github.com/ndmovementcoach/yeller/issues/new?title=" + subject + "&body=" + body;
    });

    function openTargetDetails() {
      if (!location.hash) return;
      const target = document.querySelector(location.hash);
      if (target && target.tagName === "DETAILS") target.open = true;
    }
    window.addEventListener("hashchange", openTargetDetails);
    openTargetDetails();
  }

  function tickClock() {
    const nm = nowMinutes();
    $("#screenClock").textContent = hhmm(nm);
  }

  let lastDay = today();
  let lastMin = nowMinutes();
  function tick() {
    tickClock();
    const d = today();
    const m = nowMinutes();
    if (d !== lastDay) {
      lastDay = d;
      deferredId = ""; deferredDay = "";
      save(); lastMin = m; render();
    } else if (m !== lastMin) {
      lastMin = m;
      render();
    }
  }

  if (!load()) seedTasks();
  if (dayStr() !== deferredDay) { deferredId = ""; deferredDay = ""; }
  bind();
  tickClock();
  render();
  setInterval(tick, 1000);
})();
