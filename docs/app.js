/* Yeller demo — runs entirely in the browser, mirrors the device UI. */
(() => {
  const $ = (s) => document.querySelector(s);
  const $$ = (s) => Array.from(document.querySelectorAll(s));

  const STORAGE = "yeller-demo-v1";
  const DEFAULTS = [
    { id: "t1", title: "Take meds", focus: 5, done: false },
    { id: "t2", title: "Reply to Sam's email", focus: 15, done: false },
    { id: "t3", title: "10-minute walk outside", focus: 10, done: false },
    { id: "t4", title: "Start the washing", focus: 5, done: false },
  ];

  let tasks = [];
  let mode = "local"; // local | ha
  let view = "now";   // now | today | done
  let remaining = 5 * 60;
  let total = 5 * 60;
  let streak = 0;
  let timer = null;

  function uid() { return "t" + Math.random().toString(36).slice(2, 9); }
  function save() { try { localStorage.setItem(STORAGE, JSON.stringify({ tasks, mode, remaining, total, streak })); } catch (e) {} }
  function load() {
    try {
      const raw = localStorage.getItem(STORAGE);
      if (!raw) return false;
      const d = JSON.parse(raw);
      if (!Array.isArray(d.tasks) || !d.tasks.length) return false;
      tasks = d.tasks.map(t => ({ id: t.id || uid(), title: String(t.title || "Task"), focus: Math.max(1, +t.focus || 15), done: !!t.done }));
      mode = d.mode === "ha" ? "ha" : "local";
      remaining = Math.max(0, +d.remaining || 0);
      total = Math.max(1, +d.total || 1);
      streak = Math.max(0, +d.streak || 0);
      return true;
    } catch (e) { return false; }
  }
  function reset() {
    tasks = DEFAULTS.map(t => ({ ...t, id: uid() }));
    mode = "local"; streak = 0;
    remaining = tasks[0].focus * 60; total = remaining;
    view = "now";
    save(); render(); toast("Back to the demo list.");
  }

  function current() { return tasks.find(t => !t.done) || null; }
  function openTasks() { return tasks.filter(t => !t.done); }
  function doneTasks() { return tasks.filter(t => t.done); }

  function ensureTimer() {
    const c = current();
    if (!c) { remaining = 0; total = 1; return; }
    // if remaining is out of sync (e.g. after load with different current), clamp
    if (remaining > c.focus * 60 * 3) { remaining = c.focus * 60; total = remaining; }
    if (total <= 0) { total = c.focus * 60; remaining = total; }
  }

  function fmt(sec) {
    sec = Math.max(0, Math.floor(sec));
    const m = String(Math.floor(sec / 60)).padStart(2, "0");
    const s = String(sec % 60).padStart(2, "0");
    return m + ":" + s;
  }

  function esc(s) { return String(s).replace(/[&<>"]/g, c => ({ "&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;" }[c])); }

  function toast(msg) {
    const el = $("#screenToast");
    el.textContent = msg;
    el.classList.add("is-show");
    clearTimeout(toast._t);
    toast._t = setTimeout(() => el.classList.remove("is-show"), 1600);
  }

  function confetti() {
    const host = $("#demoScreen");
    const c = document.createElement("canvas");
    c.width = host.clientWidth; c.height = host.clientHeight;
    c.style.cssText = "position:absolute;inset:0;width:100%;height:100%;pointer-events:none;z-index:5";
    host.appendChild(c);
    const ctx = c.getContext("2d");
    const parts = Array.from({length: 40}, () => ({
      x: c.width * (0.2 + Math.random()*0.6), y: c.height*0.45,
      vx: (Math.random()-0.5)*5, vy: -Math.random()*5 - 2,
      g: 0.18 + Math.random()*0.1, s: 4+Math.random()*5,
      r: Math.random()*Math.PI, vr: (Math.random()-0.5)*0.2,
      col: ["#ffd23f","#f0a800","#4aa06a","#5a8fc7","#e07a5a"][Math.floor(Math.random()*5)]
    }));
    let frame = 0;
    function step(){
      ctx.clearRect(0,0,c.width,c.height);
      parts.forEach(p=>{ p.vy+=p.g; p.x+=p.vx; p.y+=p.vy; p.r+=p.vr; ctx.save(); ctx.translate(p.x,p.y); ctx.rotate(p.r); ctx.fillStyle=p.col; ctx.fillRect(-p.s/2,-p.s/2,p.s,p.s*0.6); ctx.restore(); });
      if(++frame < 70) requestAnimationFrame(step); else c.remove();
    }
    requestAnimationFrame(step);
  }
  function render() {
    const c = current();
    const open = openTasks();
    const done = doneTasks();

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

    // now view
    if (c) {
      $("#nowLabel").textContent = "Right now";
      $("#nowTask").textContent = c.title;
      $("#nowTimer").textContent = fmt(remaining);
      const pct = total > 0 ? Math.max(0, Math.min(1, remaining / total)) : 0;
      $("#nowFill").style.width = (pct * 100) + "%";
      const fill = $("#nowFill");
      if (remaining <= 0) fill.style.background = "linear-gradient(90deg,#e07a5a,#d0614a)";
      else if (remaining <= 120) fill.style.background = "linear-gradient(90deg,#f0c040,#e8a900)";
      else fill.style.background = "linear-gradient(90deg,#7bc67e,#9fd86a)";
      $("#nowTimer").style.color = remaining <= 0 ? "#c4503a" : "#1a1815";
      const idx = tasks.filter(t => !t.done).indexOf(c);
      $("#nowStep").textContent = (idx + 1) + " of " + open.length;
      $("#nowStreak").textContent = streak + " done today";
      $("#btnDone").disabled = false; $("#btnSnooze").disabled = false; $("#btnSkip").disabled = false;
    } else {
      $("#nowLabel").textContent = "All clear";
      $("#nowTask").textContent = "Nothing on the list";
      $("#nowTimer").textContent = "00:00";
      $("#nowFill").style.width = "0%";
      $("#nowStep").textContent = "0 of 0";
      $("#nowStreak").textContent = streak + " done today";
      $("#btnDone").disabled = true; $("#btnSnooze").disabled = true; $("#btnSkip").disabled = true;
    }

    // today list
    const tl = $("#todayList");
    tl.innerHTML = "";
    open.forEach(t => {
      const li = document.createElement("li");
      const cur = c && t.id === c.id;
      if (cur) li.className = "is-current";
      li.innerHTML = '<span class="screen-list__dot" aria-hidden="true"></span><span class="screen-list__name">' + esc(t.title) + '</span><span class="screen-list__time">' + t.focus + ' min</span>';
      tl.appendChild(li);
    });
    if (!open.length) tl.innerHTML = '<li><span class="screen-list__name" style="color:#8a847a">Nothing left. Nice.</span></li>';

    // done list
    const dl = $("#doneList");
    dl.innerHTML = "";
    done.forEach(t => {
      const li = document.createElement("li");
      li.innerHTML = '<span class="screen-list__check" aria-hidden="true">&#10003;</span><span class="screen-list__name">' + esc(t.title) + '</span>';
      dl.appendChild(li);
    });
    $("#doneEmpty").style.display = done.length ? "none" : "block";

    // side list
    const list = $("#taskList");
    list.innerHTML = "";
    tasks.forEach(t => {
      const li = document.createElement("li");
      const cur = c && t.id === c.id && !t.done;
      li.innerHTML = '<span class="task-list__name' + (t.done ? ' is-done' : '') + '">' + esc(t.title) + '</span>'
        + '<span class="task-list__meta">' + (t.done ? 'done' : t.focus + ' min') + '</span>'
        + (!t.done && !cur ? ' <button class="task-list__btn task-list__btn--pick" data-pick="'+esc(t.id)+'">Focus</button>' : '')
        + (!t.done ? ' <button class="task-list__btn" data-done="'+esc(t.id)+'">Done</button>' : '');
      list.appendChild(li);
    });

    // mode
    $$(".segmented__btn[data-mode]").forEach(b => {
      const on = b.dataset.mode === mode;
      b.classList.toggle("is-active", on);
      b.setAttribute("aria-checked", on ? "true" : "false");
    });
    $("#modeNote").textContent = mode === "ha"
      ? "Yeller reads a todo list from Home Assistant and marks items complete there. If HA is unreachable it keeps working from a local copy."
      : "Tasks live on the device. No account, no cloud \u2014 it works out of the box.";
    const ha = $("#haPanel"); ha.style.outline = mode === "ha" ? "2px solid #ffd23f" : "none";
  }

  function selectTask(id) {
    const t = tasks.find(x => x.id === id && !x.done);
    if (!t) return;
    // move to front of open tasks by swapping order: simplest is to set remaining/total and mark current via order
    tasks = tasks.filter(x => x.id !== id).concat([]);
    // rebuild: chosen first among open, preserve done at end
    const done = tasks.filter(x => x.done);
    const open = [t, ...tasks.filter(x => !x.done && x.id !== id)];
    tasks = open.concat(done);
    remaining = t.focus * 60; total = remaining; view = "now";
    save(); render();
  }

  function markDone(id) {
    const t = tasks.find(x => x.id === id && !x.done);
    if (!t) return;
    t.done = true; streak++;
    const n = current();
    if (n) { remaining = n.focus * 60; total = remaining; } else { remaining = 0; total = 1; }
    save(); render(); confetti(); toast("Off the list.");
  }

  function skip(id) {
    const idx = tasks.findIndex(x => x.id === id && !x.done);
    if (idx < 0) return;
    const [t] = tasks.splice(idx, 1);
    // place before first done, i.e. end of open list
    const firstDone = tasks.findIndex(x => x.done);
    if (firstDone === -1) tasks.push(t); else tasks.splice(firstDone, 0, t);
    const n = current();
    if (n) { remaining = n.focus * 60; total = remaining; }
    save(); render(); toast("Skipped for now.");
  }

  function snooze() {
    const c = current(); if (!c) return;
    remaining += 5 * 60; total = Math.max(total, remaining);
    save(); render(); toast("+5 minutes.");
  }
  function bind() {
    // nav
    const toggle = $("#navToggle");
    const nav = $("#siteNav");
    toggle.addEventListener("click", () => {
      const open = nav.classList.toggle("is-open");
      toggle.setAttribute("aria-expanded", open ? "true" : "false");
    });
    nav.querySelectorAll("a").forEach(a => a.addEventListener("click", () => { nav.classList.remove("is-open"); toggle.setAttribute("aria-expanded","false"); }));

    // tabs
    $$(".screen-ui__tab[data-view]").forEach(btn => btn.addEventListener("click", () => { view = btn.dataset.view; render(); }));

    // actions
    $("#btnDone").addEventListener("click", () => { const c = current(); if (c) markDone(c.id); });
    $("#btnSnooze").addEventListener("click", snooze);
    $("#btnSkip").addEventListener("click", () => { const c = current(); if (c) skip(c.id); });
    $("#btnReset").addEventListener("click", reset);

    // add
    $("#addForm").addEventListener("submit", (e) => {
      e.preventDefault();
      const inp = $("#taskInput");
      const title = inp.value.trim();
      if (!title) return;
      tasks.push({ id: uid(), title, focus: 15, done: false });
      if (openTasks().length === 1) { remaining = 15*60; total = remaining; }
      inp.value = ""; save(); render(); toast("Added.");
    });

    // side list actions
    $("#taskList").addEventListener("click", (e) => {
      const d = e.target.closest("[data-done]");
      const p = e.target.closest("[data-pick]");
      if (d) markDone(d.getAttribute("data-done"));
      else if (p) selectTask(p.getAttribute("data-pick"));
    });

    // mode
    $$(".segmented__btn[data-mode]").forEach(btn => btn.addEventListener("click", () => { mode = btn.dataset.mode; save(); render(); }));

    // feedback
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

    // step-by-step anchor opens details
    function openTargetDetails() {
      if (!location.hash) return;
      const target = document.querySelector(location.hash);
      if (target && target.tagName === "DETAILS") target.open = true;
    }
    window.addEventListener("hashchange", openTargetDetails);
    openTargetDetails();
  }

  function tick() {
    const c = current();
    if (c && remaining > 0) {
      remaining--;
      // cheap partial update
      $("#nowTimer").textContent = fmt(remaining);
      const pct = total > 0 ? Math.max(0, Math.min(1, remaining / total)) : 0;
      $("#nowFill").style.width = (pct * 100) + "%";
      const fill = $("#nowFill");
      if (remaining <= 0) fill.style.background = "linear-gradient(90deg,#e07a5a,#d0614a)";
      else if (remaining <= 120) fill.style.background = "linear-gradient(90deg,#f0c040,#e8a900)";
      else fill.style.background = "linear-gradient(90deg,#7bc67e,#9fd86a)";
      $("#nowTimer").style.color = remaining <= 0 ? "#c4503a" : "#1a1815";
      if (remaining === 0) toast("Time's up. Finish or +5.");
      if (remaining % 15 === 0) save();
    }
  }

  function startClock() {
    const tickClock = () => { const d = new Date(); $("#screenClock").textContent = String(d.getHours()).padStart(2,"0") + ":" + String(d.getMinutes()).padStart(2,"0"); };
    tickClock(); setInterval(tickClock, 15000);
  }

  // boot
  if (!load()) reset(); else { ensureTimer(); render(); }
  bind();
  startClock();
  setInterval(tick, 1000);
})();
