/* OpenKuma app prototype: screen switching, live EQ curve, small states. */
(function () {
  "use strict";

  var screens = {
    device: document.getElementById("s-device"),
    sound: document.getElementById("s-sound"),
    controls: document.getElementById("s-controls"),
    info: document.getElementById("s-info")
  };

  var ctaRow = document.getElementById("cta-row");
  var navButtons = document.querySelectorAll(".nav button");

  function show(name) {
    Object.keys(screens).forEach(function (k) {
      screens[k].classList.toggle("on", k === name);
    });
    navButtons.forEach(function (b) {
      b.classList.toggle("on", b.dataset.nav === name);
    });
    ctaRow.style.display = name === "device" ? "flex" : "none";
    if (name === "sound") draw();
  }

  document.addEventListener("click", function (e) {
    var t = e.target.closest("[data-nav]");
    if (t) show(t.dataset.nav);
  });

  /* ── EQ curve ─────────────────────────────────────── */
  var F_MIN = 20, F_MAX = 20000, W = 300, H = 132, MID = 66, RANGE = 12;
  var inputs = [].slice.call(document.querySelectorAll("#bands input"));
  var line = document.getElementById("line");
  var fill = document.getElementById("fill");
  var knobs = document.getElementById("knobs");

  var presets = {
    studio: [0, 0, 0, 0, 0],
    bass: [7, 3.5, 0, -1, -1.5],
    vocal: [-2, 0, 2.5, 3.5, 1],
    flat: [0, 0, 0, 0, 0]
  };

  function logPos(f) {
    return (Math.log(f / F_MIN) / Math.log(F_MAX / F_MIN)) * W;
  }

  function response(x) {
    // map pixel to frequency, sum gaussian bumps in log space
    var f = F_MIN * Math.pow(F_MAX / F_MIN, x / W);
    var g = 0;
    inputs.forEach(function (inp) {
      var fc = parseFloat(inp.dataset.f);
      var gain = parseFloat(inp.value);
      var d = Math.log2(f / fc);
      g += gain * Math.exp(-(d * d) / (2 * 0.62 * 0.62));
    });
    return g;
  }

  function draw() {
    if (!line) return;
    var d = "", fd = "";
    for (var x = 0; x <= W; x += 2) {
      var g = Math.max(-RANGE, Math.min(RANGE, response(x)));
      var y = MID - (g / RANGE) * (H / 2 - 12);
      d += (x === 0 ? "M" : "L") + x.toFixed(1) + " " + y.toFixed(1);
    }
    line.setAttribute("d", d);
    fd = d + " L " + W + " " + H + " L 0 " + H + " Z";
    fill.setAttribute("d", fd);

    var k = "";
    inputs.forEach(function (inp) {
      var x = logPos(parseFloat(inp.dataset.f));
      var g = parseFloat(inp.value);
      var y = MID - (g / RANGE) * (H / 2 - 12);
      k += '<circle cx="' + x.toFixed(1) + '" cy="' + y.toFixed(1) + '" r="4" fill="#0b0b0c" stroke="#c8ff4d" stroke-width="2"/>';
      inp.nextElementSibling.textContent = (g > 0 ? "+" : "") + g.toFixed(1);
    });
    knobs.innerHTML = k;
  }

  inputs.forEach(function (inp) {
    inp.addEventListener("input", function () {
      document.querySelectorAll("#presets .chip").forEach(function (c) { c.classList.remove("on"); });
      draw();
    });
  });

  document.querySelectorAll("#presets .chip").forEach(function (chip) {
    chip.addEventListener("click", function () {
      document.querySelectorAll("#presets .chip").forEach(function (c) { c.classList.remove("on"); });
      chip.classList.add("on");
      var p = presets[chip.dataset.preset];
      inputs.forEach(function (inp, i) { inp.value = p[i]; });
      draw();
    });
  });

  /* ── toggles ──────────────────────────────────────── */
  document.addEventListener("click", function (e) {
    var sw = e.target.closest("[data-toggle]");
    if (sw) sw.classList.toggle("on");
  });

  /* ── reconnect / update ───────────────────────────── */
  var connect = document.getElementById("connect");
  if (connect) {
    var original = connect.textContent;
    connect.addEventListener("click", function () {
      connect.textContent = "Connecting…";
      setTimeout(function () {
        connect.textContent = "Connected";
        setTimeout(function () { connect.textContent = original; }, 1400);
      }, 900);
    });
  }

  var upd = document.getElementById("upd"), bar = document.getElementById("bar");
  if (upd) {
    upd.addEventListener("click", function () {
      var p = 0;
      upd.textContent = "Checking…";
      var t = setInterval(function () {
        p = Math.min(100, p + 7 + Math.random() * 9);
        bar.style.width = p + "%";
        if (p >= 100) {
          clearInterval(t);
          upd.textContent = "Up to date";
          setTimeout(function () { upd.textContent = "Check"; bar.style.width = "0"; }, 1800);
        }
      }, 130);
    });
  }

  /* ── start ────────────────────────────────────────── */
  show("device");
  draw();
})();

/* ── theme ────────────────────────────────────────── */
(function () {
  var btn = document.getElementById("theme");
  if (!btn) return;
  btn.addEventListener("click", function () {
    var next = document.documentElement.dataset.theme === "light" ? "dark" : "light";
    document.documentElement.dataset.theme = next;
    try { localStorage.setItem("ok-theme", next); } catch (e) {}
  });
})();

/* ── the bar's silhouette stretches to the touched area ── */
(function () {
  var nav = document.querySelector(".nav");
  var blob = document.querySelector(".goo-blob");
  if (!nav || !blob) return;

  var W = 58;
  var down = false;

  function move(x, y, grow) {
    var r = nav.getBoundingClientRect();
    var px = Math.min(r.width - W, Math.max(0, x - r.left - W / 2));
    var py = Math.min(r.height - W, Math.max(0, y - r.top - W / 2));
    blob.style.setProperty("--bx", px + "px");
    blob.style.setProperty("--by", py + "px");
    blob.style.transform = "translate(" + px + "px," + py + "px) scale(" + grow + ")";
    return { x: px, y: py };
  }

  nav.addEventListener("pointerdown", function (e) {
    down = true;
    nav.classList.add("open", "live");
    move(e.clientX, e.clientY, 1.35);
    try { nav.setPointerCapture(e.pointerId); } catch (err) {}
  });

  nav.addEventListener("pointermove", function (e) {
    if (!down) return;
    move(e.clientX, e.clientY, 1.45);
  });

  function release() {
    if (!down) return;
    down = false;
    nav.classList.remove("live");
    blob.style.transform = blob.style.transform.replace(/scale\([^)]*\)/, "scale(.35)");
    nav.classList.remove("open");
  }
  window.addEventListener("pointerup", release);
  window.addEventListener("pointercancel", release);
})();

/* ── theme ────────────────────────────────────────── */
(function () {
  var btn = document.getElementById("theme");
  if (!btn) return;
  btn.addEventListener("click", function () {
    var next = document.documentElement.dataset.theme === "light" ? "dark" : "light";
    document.documentElement.dataset.theme = next;
    try { localStorage.setItem("ok-theme", next); } catch (e) {}
  });
})();

/* ── a small glass circle grows under the finger and can be dragged ── */
(function () {
  var nav = document.querySelector(".nav");
  var dot = document.querySelector(".nav-dot");
  if (!nav || !dot) return;

  var SIZE = 46;
  var down = false;

  function place(x, y, scaleHint) {
    var r = nav.getBoundingClientRect();
    var px = Math.min(r.width - SIZE, Math.max(0, x - r.left - SIZE / 2));
    var py = Math.min(r.height - SIZE, Math.max(0, y - r.top - SIZE / 2));
    dot.style.setProperty("--x", px + "px");
    dot.style.setProperty("--y", py + "px");
    return { x: px, y: py };
  }

  function nearest(px, py) {
    var best = null, bd = 1e9;
    nav.querySelectorAll("button").forEach(function (b) {
      var br = b.getBoundingClientRect();
      var nr = nav.getBoundingClientRect();
      var cx = br.left + br.width / 2 - nr.left - SIZE / 2;
      var cy = br.top + br.height / 2 - nr.top - SIZE / 2;
      var d = (cx - px) * (cx - px) + (cy - py) * (cy - py);
      if (d < bd) { bd = d; best = { b: b, x: cx, y: cy }; }
    });
    return best;
  }

  function mark(px, py) {
    var b = nearest(px, py);
    nav.querySelectorAll("button").forEach(function (x) { x.classList.remove("near"); });
    if (b) b.b.classList.add("near");
    return b;
  }

  nav.addEventListener("pointerdown", function (e) {
    down = true;
    dot.classList.remove("settle");
    var p = place(e.clientX, e.clientY);
    dot.classList.add("on");
    mark(p.x, p.y);
    try { nav.setPointerCapture(e.pointerId); } catch (err) {}
  });

  nav.addEventListener("pointermove", function (e) {
    if (!down) return;
    var p = place(e.clientX, e.clientY);
    mark(p.x, p.y);
  });

  function release(e) {
    if (!down) return;
    down = false;
    var p = place(e.clientX, e.clientY);
    var b = mark(p.x, p.y);
    if (b) { dot.style.setProperty("--x", b.x + "px"); dot.style.setProperty("--y", b.y + "px"); }
    dot.classList.remove("on");
    dot.classList.add("settle");
    nav.querySelectorAll("button").forEach(function (x) { x.classList.remove("near"); });
    setTimeout(function () { dot.classList.remove("settle"); }, 420);
  }
  window.addEventListener("pointerup", release);
  window.addEventListener("pointercancel", release);
})();

/* ── theme ────────────────────────────────────────── */
(function () {
  var btn = document.getElementById("theme");
  if (!btn) return;
  btn.addEventListener("click", function () {
    var next = document.documentElement.dataset.theme === "light" ? "dark" : "light";
    document.documentElement.dataset.theme = next;
    try { localStorage.setItem("ok-theme", next); } catch (e) {}
  });
})();

/* ── the bar itself lifts and expands under the finger ── */
(function () {
  var nav = document.querySelector(".nav");
  var phone = document.querySelector(".phone");
  if (!nav || !phone) return;

  var LIFT = 1.05;
  var down = false, sx = 0, sy = 0, ox = 50, oy = 50;

  function originAt(x, y) {
    var r = nav.getBoundingClientRect();
    // read the point relative to the *unscaled* bar
    var base = nav.getBoundingClientRect();
    var px = (x - base.left) / base.width;
    var py = (y - base.top) / base.height;
    ox = Math.min(92, Math.max(8, px * 100));
    oy = Math.min(88, Math.max(12, py * 100));
    nav.style.transformOrigin = ox + "% " + oy + "%";
  }

  nav.addEventListener("pointerdown", function (e) {
    if (!nav.dataset.base) nav.dataset.base = "1";
    down = true;
    sx = e.clientX; sy = e.clientY;
    originAt(e.clientX, e.clientY);
    nav.classList.add("lift");
    try { nav.setPointerCapture(e.pointerId); } catch (err) {}
  });

  nav.addEventListener("pointermove", function (e) {
    if (!down) return;
    var dx = e.clientX - sx, dy = e.clientY - sy;
    nav.style.transform = "translate(" + dx * 0.6 + "px," + dy * 0.3 + "px) scale(" + LIFT + ")";
  });

  function release() {
    if (!down) return;
    down = false;
    nav.classList.remove("lift");
    nav.style.transform = "";
  }
  window.addEventListener("pointerup", release);
  window.addEventListener("pointercancel", release);
})();
