(function () {
  var newsBody = document.getElementById("newsBody");
  var newsMeta = document.getElementById("newsMeta");
  var newsMoreBtn = document.getElementById("newsMoreBtn");
  var releaseUrl = "https://github.com/Ezz-lol/boiii-free/releases";
  var MONTHS = [
    "Jan",
    "Feb",
    "Mar",
    "Apr",
    "May",
    "Jun",
    "Jul",
    "Aug",
    "Sep",
    "Oct",
    "Nov",
    "Dec",
  ];

  function openUrl(url) {
    try {
      window.getExternal().openUrl(url);
    } catch (e) {}
  }

  function escapeHtml(text) {
    return String(text)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;");
  }

  function formatDate(iso) {
    var m = /^(\d{4})-(\d{2})-(\d{2})/.exec(iso || "");
    if (!m) return "";
    return (
      MONTHS[parseInt(m[2], 10) - 1] + " " + parseInt(m[3], 10) + ", " + m[1]
    );
  }

  function inline(text) {
    return escapeHtml(text)
      .replace(/`([^`]+)`/g, "<code>$1</code>")
      .replace(/\*\*([^*]+)\*\*/g, "<strong>$1</strong>")
      .replace(/\[([^\]]+)\]\([^)]+\)/g, "$1");
  }

  function renderMarkdown(source) {
    var lines = String(source || "")
      .replace(/\r/g, "")
      .split("\n");
    var html = "";
    var inList = false;
    var para = [];

    function flushPara() {
      if (para.length) {
        html += "<p>" + inline(para.join(" ")) + "</p>";
        para = [];
      }
    }

    function closeList() {
      if (inList) {
        html += "</ul>";
        inList = false;
      }
    }

    for (var i = 0; i < lines.length; i++) {
      var line = lines[i].replace(/\s+$/, "");
      var heading = /^#{1,6}\s+(.*)$/.exec(line);
      var item = /^\s*[-*]\s+(.*)$/.exec(line);
      if (/^\*\*Full Changelog/i.test(line)) continue;
      if (heading) {
        flushPara();
        closeList();
        if (/^contributors$/i.test(heading[1])) break;
        html += "<h4>" + inline(heading[1]) + "</h4>";
      } else if (item) {
        flushPara();
        if (!inList) {
          html += "<ul>";
          inList = true;
        }
        html += "<li>" + inline(item[1]) + "</li>";
      } else if (!line) {
        flushPara();
        closeList();
      } else {
        closeList();
        para.push(line);
      }
    }
    flushPara();
    closeList();
    return html;
  }

  var newsSelect = document.getElementById("newsVersionSelect");
  var newsReleases = [];

  function renderRelease(index) {
    var release = newsReleases[index];
    if (!release) return;
    releaseUrl =
      release.html_url || "https://github.com/Ezz-lol/boiii-free/releases";
    if (newsMeta) {
      var tag = "";
      if (release.prerelease)
        tag = '<span class="news-tag pre">Pre-release</span>';
      else if (index === 0) tag = '<span class="news-tag">Latest</span>';
      newsMeta.innerHTML =
        "<strong>" +
        escapeHtml(release.name || release.tag_name || "") +
        "</strong>" +
        escapeHtml(formatDate(release.published_at)) +
        tag;
    }
    var html = renderMarkdown(release.body);
    newsBody.innerHTML =
      html || '<div class="news-empty">No notes for this release.</div>';
    newsBody.scrollTop = 0;
  }

  function showNews(releases) {
    if (!newsBody) return;
    if (!releases || !releases.length) {
      newsBody.innerHTML =
        '<div class="news-empty">Release notes are unavailable right now.</div>';
      if (newsSelect) newsSelect.style.display = "none";
      return;
    }
    newsReleases = [];
    for (var i = 0; i < releases.length; i++) {
      if (releases[i] && !releases[i].draft) newsReleases.push(releases[i]);
    }
    if (newsSelect) {
      var options = "";
      for (var j = 0; j < newsReleases.length; j++) {
        options +=
          '<option value="' +
          j +
          '">' +
          escapeHtml(newsReleases[j].tag_name || "Release " + (j + 1)) +
          "</option>";
      }
      newsSelect.innerHTML = options;
      newsSelect.style.display = newsReleases.length > 1 ? "" : "none";
      newsSelect.onchange = function () {
        renderRelease(parseInt(newsSelect.value, 10) || 0);
      };
    }
    renderRelease(0);
  }

  if (newsMoreBtn) {
    newsMoreBtn.onclick = function () {
      openUrl(releaseUrl);
    };
  }

  window.onLauncherReleases = showNews;
  if (window.launcherReleases !== undefined) {
    showNews(window.launcherReleases);
  } else {
    setTimeout(function () {
      if (window.launcherReleases === undefined) showNews(false);
    }, 15000);
  }

  function goToPage(page) {
    var btn = document.querySelector('.nav-btn[data-page="' + page + '"]');
    if (btn) btn.click();
  }

  function closeTopLayer() {
    var popups = document.querySelectorAll(".popup-backdrop.active");
    if (popups.length) {
      var popup = popups[popups.length - 1];
      var close = popup.querySelector(".popup-close");
      if (close) close.click();
      else popup.classList.remove("active");
      return true;
    }
    var modals = [
      ["workshopModal", "workshopModalClose"],
      ["libraryModal", "libraryModalClose"],
    ];
    for (var i = 0; i < modals.length; i++) {
      var modal = document.getElementById(modals[i][0]);
      if (modal && modal.classList.contains("active")) {
        var btn = document.getElementById(modals[i][1]);
        if (btn) btn.click();
        return true;
      }
    }
    var version = document.getElementById("versionDropdown");
    if (version && version.className.indexOf("open") !== -1) {
      version.className = "version-selector-container";
      return true;
    }
    return false;
  }

  var PAGES = ["main", "workshop", "library", "friends", "settings"];

  document.addEventListener("keydown", function (e) {
    var key = e.key || "";
    var code = e.keyCode || e.which;
    if (key === "Escape" || code === 27) {
      if (closeTopLayer()) e.preventDefault();
      return;
    }
    if (!e.ctrlKey || e.altKey) return;
    if (code >= 49 && code <= 53) {
      e.preventDefault();
      goToPage(PAGES[code - 49]);
    } else if (key === "Enter" || code === 13) {
      var page = document.body.getAttribute("data-page");
      var play = document.getElementById("playBtn");
      if (page === "main" && play && !play.disabled) {
        e.preventDefault();
        play.click();
      }
    } else if (code === 70) {
      var target = null;
      var current = document.body.getAttribute("data-page");
      if (current === "library")
        target = document.getElementById("librarySearchInput");
      else if (current === "workshop")
        target = document.getElementById("workshopSearchInput");
      if (target) {
        e.preventDefault();
        target.focus();
        target.select();
      }
    }
  });

  var pathDisplay = document.getElementById("currentPathDisplay");
  if (pathDisplay) {
    var syncTitle = function () {
      pathDisplay.title = pathDisplay.textContent || "";
    };
    syncTitle();
    pathDisplay.onmouseover = syncTitle;
  }
})();
