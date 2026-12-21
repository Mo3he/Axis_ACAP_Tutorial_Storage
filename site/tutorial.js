// Theme toggle, copy buttons and remembered tabs for the tutorial pages.
(function () {
  var html = document.documentElement;
  var sun = document.getElementById("iconSun");
  var moon = document.getElementById("iconMoon");
  function applyTheme(theme) {
    if (theme === "light") {
      html.setAttribute("data-theme", "light");
      sun.style.display = "none";
      moon.style.display = "block";
    } else {
      html.removeAttribute("data-theme");
      sun.style.display = "block";
      moon.style.display = "none";
    }
  }
  var lightQuery = window.matchMedia("(prefers-color-scheme: light)");
  applyTheme(localStorage.getItem("theme") || (lightQuery.matches ? "light" : "dark"));
  document.getElementById("themeToggle").addEventListener("click", function () {
    var next = html.getAttribute("data-theme") === "light" ? "dark" : "light";
    localStorage.setItem("theme", next);
    applyTheme(next);
  });
  lightQuery.addEventListener("change", function (e) {
    if (!localStorage.getItem("theme")) applyTheme(e.matches ? "light" : "dark");
  });

  document.querySelectorAll(".code .copy").forEach(function (button) {
    button.addEventListener("click", function () {
      var text = button.parentElement.querySelector("code").textContent;
      navigator.clipboard.writeText(text).then(function () {
        button.textContent = "Copied";
        setTimeout(function () {
          button.textContent = "Copy";
        }, 1500);
      });
    });
  });

  // Picking "Windows" in one tab group picks it everywhere, on every page.
  function selectTab(group, key) {
    document.querySelectorAll('.tabs[data-group="' + group + '"]').forEach(function (tabs) {
      if (!tabs.querySelector('.tab-panel[data-tab="' + key + '"]')) return;
      tabs.querySelectorAll(".tab-list button").forEach(function (b) {
        b.setAttribute("aria-selected", String(b.dataset.tab === key));
      });
      tabs.querySelectorAll(".tab-panel").forEach(function (p) {
        p.hidden = p.dataset.tab !== key;
      });
    });
  }
  document.querySelectorAll(".tabs").forEach(function (tabs) {
    var group = tabs.dataset.group;
    tabs.querySelectorAll(".tab-list button").forEach(function (button) {
      button.addEventListener("click", function () {
        localStorage.setItem("tab-" + group, button.dataset.tab);
        selectTab(group, button.dataset.tab);
      });
    });
  });
  var groups = {};
  document.querySelectorAll(".tabs").forEach(function (t) {
    groups[t.dataset.group] = true;
  });
  Object.keys(groups).forEach(function (group) {
    var saved = localStorage.getItem("tab-" + group);
    if (!saved && group === "os") {
      var p = navigator.userAgent;
      saved = /Windows/.test(p) ? "windows" : /Mac/.test(p) ? "macos" : "linux";
    }
    if (saved) selectTab(group, saved);
  });

  // Highlight the section being read in the sidebar.
  var tocLinks = Array.prototype.slice.call(document.querySelectorAll(".lesson-nav .toc a"));
  if (tocLinks.length && "IntersectionObserver" in window) {
    var headings = tocLinks.map(function (a) {
      return document.getElementById(a.getAttribute("href").slice(1));
    });
    var mark = function () {
      var current = 0;
      headings.forEach(function (h, i) {
        if (h && h.getBoundingClientRect().top < 120) current = i;
      });
      tocLinks.forEach(function (a, i) {
        a.classList.toggle("active", i === current);
      });
    };
    addEventListener("scroll", mark, { passive: true });
    mark();
  }
})();
