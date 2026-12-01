/* Scroll reveals, counters, flash-map readout. No dependencies. */

(function () {
  "use strict";

  var reduce = window.matchMedia("(prefers-reduced-motion: reduce)").matches;

  /* ── reveal on scroll ─────────────────────────────── */
  var targets = document.querySelectorAll(".reveal");
  if (reduce || !("IntersectionObserver" in window)) {
    targets.forEach(function (el) { el.classList.add("in"); });
  } else {
    var io = new IntersectionObserver(function (entries) {
      entries.forEach(function (e) {
        if (!e.isIntersecting) return;
        var el = e.target;
        var sibs = Array.prototype.slice.call(el.parentNode.children)
          .filter(function (n) { return n.classList && n.classList.contains("reveal"); });
        var i = Math.max(0, sibs.indexOf(el));
        el.style.transitionDelay = Math.min(i * 70, 280) + "ms";
        el.classList.add("in");
        io.unobserve(el);
      });
    }, { threshold: 0.12, rootMargin: "0px 0px -8% 0px" });
    targets.forEach(function (el) { io.observe(el); });
  }

  /* ── counters ─────────────────────────────────────── */
  function animateCount(el) {
    var target = parseFloat(el.dataset.count);
    var suffix = el.dataset.suffix || "";
    var sep = el.dataset.sep;
    var start = performance.now();
    var dur = 1100;

    function fmt(n) {
      var s = String(Math.round(n));
      if (sep) s = s.replace(/\B(?=(\d{3})+(?!\d))/g, " ");
      return s + suffix;
    }
    if (reduce) { el.textContent = fmt(target); return; }

    function tick(now) {
      var p = Math.min(1, (now - start) / dur);
      var eased = 1 - Math.pow(1 - p, 3);
      el.textContent = fmt(target * eased);
      if (p < 1) requestAnimationFrame(tick);
      else el.textContent = fmt(target);
    }
    requestAnimationFrame(tick);
  }

  var counters = document.querySelectorAll("[data-count]");
  if ("IntersectionObserver" in window) {
    var co = new IntersectionObserver(function (entries) {
      entries.forEach(function (e) {
        if (!e.isIntersecting) return;
        animateCount(e.target);
        co.unobserve(e.target);
      });
    }, { threshold: 0.6 });
    counters.forEach(function (el) { co.observe(el); });
  } else {
    counters.forEach(animateCount);
  }

  /* ── flash map ────────────────────────────────────── */
  var map = document.getElementById("map");
  var out = document.getElementById("map-out");
  if (map && out) {
    var readout = function (seg) {
      if (!seg) return;
      out.innerHTML = "<strong>" + seg.dataset.name + "</strong><span>" + seg.dataset.info + "</span>";
    };
    map.addEventListener("mouseover", function (e) {
      var seg = e.target.closest(".seg");
      if (!seg) return;
      map.querySelectorAll(".seg").forEach(function (s) { s.classList.remove("on"); });
      seg.classList.add("on");
      readout(seg);
    });
    map.addEventListener("click", function (e) {
      var seg = e.target.closest(".seg");
      if (seg) readout(seg);
    });
    map.addEventListener("mouseleave", function () {
      map.querySelectorAll(".seg").forEach(function (s) { s.classList.remove("on"); });
    });
  }

  /* ── tabs: keep the active state on the clicked button ── */
  var tabs = document.querySelector(".tabs");
  if (tabs) {
    tabs.addEventListener("click", function (e) {
      var b = e.target.closest("button");
      if (!b) return;
      tabs.querySelectorAll("button").forEach(function (x) { x.classList.remove("on"); });
      b.classList.add("on");
    });
  }

  /* ── smooth-scroll the cue ────────────────────────── */
  var cue = document.querySelector(".scroll-cue");
  if (cue) {
    cue.style.cursor = "pointer";
    cue.addEventListener("click", function () {
      var next = document.getElementById("flash");
      if (next) next.scrollIntoView({ behavior: reduce ? "auto" : "smooth" });
    });
  }
})();
