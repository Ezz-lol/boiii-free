(function () {
  var playerName = document.getElementById("playerName");
  var workshopId = document.getElementById("workshopId");
  var workshopStatus = document.getElementById("workshopStatus");
  var modsGrid = document.getElementById("modsGrid");
  var workshopDownloadBtn = document.getElementById("workshopDownloadBtn");
  var workshopProgress = document.getElementById("workshopProgress");
  var workshopProgressFill = document.getElementById("workshopProgressFill");
  var progressFooter = document.getElementById("progressFooter");
  var progressInfo = document.getElementById("progressInfo");
  var progressFill = document.getElementById("progressFill");
  var progressPercent = document.getElementById("progressPercent");
  var progressOpenFolder = document.getElementById("progressOpenFolder");
  var _workshopDownloadFolder = "";
  var manageInstallPopup = document.getElementById("manageInstallPopup");
  var launchOptionCards = document.querySelectorAll(
    "#launchDropdown .launch-option-card"
  );
  var modsPagination = document.getElementById("modsPagination");
  var modsPrevPageBtn = document.getElementById("modsPrevPageBtn");
  var modsNextPageBtn = document.getElementById("modsNextPageBtn");
  var modsPageLabel = document.getElementById("modsPageLabel");
  var librarySearchInput = document.getElementById("librarySearchInput");
  var librarySearchClearBtn = document.getElementById("librarySearchClearBtn");
  var libraryViewToggleBtn = document.getElementById("libraryViewToggleBtn");
  var libraryItemCount = document.getElementById("libraryItemCount");
  var workshopRefreshBtn = document.getElementById("workshopRefreshBtn");
  var modsItemsCache = [];
  var modsPage = 1;
  var modsPageSize = 12;
  var modsInitialized = false;
  var modsRefreshInFlight = false;
  var modsRefreshQueued = false;
  var libraryViewMode = "grid";
  try {
    if (localStorage.getItem("libraryViewMode") === "list")
      libraryViewMode = "list";
  } catch (e) {}

  var versionDropdown = document.getElementById("versionDropdown");
  var verDropDisplay = document.getElementById("verDropDisplay");
  var verDropText = document.getElementById("verDropText");
  var versionOptions = document.getElementById("versionOptions");
  var _versionsData = {};
  var _selectedVersion = "latest";
  var _latestVersionTag = "";

  var workshopBrowseGrid = document.getElementById("workshopBrowseGrid");
  var workshopViewToggleBtn = document.getElementById("workshopViewToggleBtn");
  var workshopSearchInput = document.getElementById("workshopSearchInput");
  var workshopSearchBtn = document.getElementById("workshopSearchBtn");
  var workshopBrowseRefreshBtn = document.getElementById(
    "workshopBrowseRefreshBtn"
  );
  var workshopBrowseClearBtn = document.getElementById(
    "workshopBrowseClearBtn"
  );
  var workshopBrowsePagination = document.getElementById(
    "workshopBrowsePagination"
  );
  var workshopBrowseItems = [];
  var workshopBrowseCurrentPage = 1;
  var workshopBrowseItemsPerPage = 10;
  var workshopBrowseLoading = false;
  var workshopBrowseMode = "browse";
  var workshopBrowseSearchTerm = "";
  var workshopBrowseError = "";
  var workshopBrowseSource = "none";
  var workshopBrowseCacheKey = "workshopBrowseCache";
  var workshopBrowseFetchedSort = "";
  var _workshopBrowsePollInterval = null;

  var workshopViewMode = "grid";
  try {
    if (localStorage.getItem("workshopViewMode") === "single") {
      workshopViewMode = "single";
    }
  } catch (e) {}

  function applyWorkshopViewMode() {
    var single = workshopViewMode === "single";
    if (workshopBrowseGrid) {
      if (single) workshopBrowseGrid.classList.add("single-column");
      else workshopBrowseGrid.classList.remove("single-column");
    }
    if (workshopViewToggleBtn) {
      workshopViewToggleBtn.textContent = single
        ? "Two columns"
        : "Single column";
      workshopViewToggleBtn.setAttribute(
        "aria-pressed",
        single ? "true" : "false"
      );
    }
  }

  if (workshopViewToggleBtn) {
    workshopViewToggleBtn.onclick = function () {
      workshopViewMode = workshopViewMode === "single" ? "grid" : "single";
      try {
        localStorage.setItem("workshopViewMode", workshopViewMode);
      } catch (e) {}
      applyWorkshopViewMode();
    };
  }
  applyWorkshopViewMode();

  var workshopOverlay = document.getElementById("workshopOverlay");
  var workshopModal = document.getElementById("workshopModal");
  var workshopModalTitle = document.getElementById("workshopModalTitle");
  var workshopModalClose = document.getElementById("workshopModalClose");
  var workshopModalImage = document.getElementById("workshopModalImage");
  var workshopModalInfo = document.getElementById("workshopModalInfo");
  var workshopModalDescription = document.getElementById(
    "workshopModalDescription"
  );
  var workshopModalViewBtn = document.getElementById("workshopModalViewBtn");
  var workshopModalDownloadBtn = document.getElementById(
    "workshopModalDownloadBtn"
  );
  var workshopFilterSelect = document.getElementById("workshopFilterSelect");
  var workshopTypeSelect = document.getElementById("workshopTypeSelect");
  var workshopModeSelect = document.getElementById("workshopModeSelect");

  var libraryOverlay = document.getElementById("libraryOverlay");
  var libraryModal = document.getElementById("libraryModal");
  var libraryModalTitle = document.getElementById("libraryModalTitle");
  var libraryModalClose = document.getElementById("libraryModalClose");
  var libraryModalImage = document.getElementById("libraryModalImage");
  var libraryModalInfo = document.getElementById("libraryModalInfo");
  var libraryModalDescription = document.getElementById(
    "libraryModalDescription"
  );
  var libraryModalViewBtn = document.getElementById("libraryModalViewBtn");
  var libraryModalOpenBtn = document.getElementById("libraryModalOpenBtn");

  if (!Array.prototype.find) {
    Array.prototype.find = function (predicate) {
      if (this == null)
        throw new TypeError("Array.prototype.find called on null or undefined");
      if (typeof predicate !== "function")
        throw new TypeError(predicate + " is not a function");
      var list = Object(this);
      var length = parseInt(list.length, 10) || 0;
      var thisArg = arguments.length > 1 ? arguments[1] : void undefined;
      for (var i = 0; i < length; i++) {
        if (predicate.call(thisArg, list[i], i, list)) return list[i];
      }
      return undefined;
    };
  }

  if (window.Element && !Element.prototype.closest) {
    Element.prototype.closest = function (selector) {
      var el = this;
      while (el && el.nodeType === 1) {
        if (el.matches && el.matches(selector)) return el;
        if (el.msMatchesSelector && el.msMatchesSelector(selector)) return el;
        el = el.parentElement;
      }
      return null;
    };
  }

  function escapeHtml(str) {
    if (!str) return "";
    return String(str)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;")
      .replace(/'/g, "&#39;");
  }

  function fixMojibake(str) {
    if (!str) return "";
    // Detect mojibake: UTF-8 bytes misinterpreted as Latin-1/Windows-1252
    // Common pattern: multi-byte sequences like Ã¢, Ã©, â˜…, â™¦ etc.
    if (
      /[\xC0-\xDF][\x80-\xBF]|[\xE0-\xEF][\x80-\xBF]{2}|[\xF0-\xF7][\x80-\xBF]{3}/.test(
        str
      )
    ) {
      try {
        var decoded = decodeURIComponent(escape(str));
        return decoded;
      } catch (e) {}
    }
    return str;
  }

  function convertBBCodeToHtml(str) {
    if (!str) return "";
    var s = escapeHtml(fixMojibake(str));
    // Headings
    s = s.replace(/\[h1\](.*?)\[\/h1\]/gi, '<h3 class="bb-h1">$1</h3>');
    s = s.replace(/\[h2\](.*?)\[\/h2\]/gi, '<h4 class="bb-h2">$1</h4>');
    s = s.replace(/\[h3\](.*?)\[\/h3\]/gi, '<h5 class="bb-h3">$1</h5>');
    // Inline formatting
    s = s.replace(/\[b\]([\s\S]*?)\[\/b\]/gi, "<strong>$1</strong>");
    s = s.replace(/\[u\]([\s\S]*?)\[\/u\]/gi, "<u>$1</u>");
    s = s.replace(/\[i\]([\s\S]*?)\[\/i\]/gi, "<em>$1</em>");
    s = s.replace(/\[strike\]([\s\S]*?)\[\/strike\]/gi, "<s>$1</s>");
    s = s.replace(
      /\[code\]([\s\S]*?)\[\/code\]/gi,
      '<code class="bb-code">$1</code>'
    );
    // Links
    s = s.replace(
      /\[url=(.*?)\]([\s\S]*?)\[\/url\]/gi,
      '<a href="$1" class="bb-link" onclick="try{window.getExternal().openUrl(this.href)}catch(e){};return false;">$2</a>'
    );
    s = s.replace(
      /\[url\](.*?)\[\/url\]/gi,
      '<a href="$1" class="bb-link" onclick="try{window.getExternal().openUrl(this.href)}catch(e){};return false;">$1</a>'
    );
    // Images
    s = s.replace(
      /\[img\](.*?)\[\/img\]/gi,
      '<img src="$1" class="bb-img" onerror="this.style.display=\'none\'">'
    );
    // Lists
    s = s.replace(/\[list\]/gi, '<ul class="bb-list">');
    s = s.replace(/\[\/list\]/gi, "</ul>");
    s = s.replace(/\[\*\]/gi, "<li>");
    // Misc
    s = s.replace(/\[hr\]/gi, '<hr class="bb-hr">');
    s = s.replace(
      /\[spoiler\]([\s\S]*?)\[\/spoiler\]/gi,
      '<span class="bb-spoiler">$1</span>'
    );
    s = s.replace(/\[noparse\]([\s\S]*?)\[\/noparse\]/gi, "$1");
    s = s.replace(
      /\[previewyoutube=(\w+)[^\]]*\][\s\S]*?\[\/previewyoutube\]/gi,
      '<a href="https://youtube.com/watch?v=$1" class="bb-link" onclick="try{window.getExternal().openUrl(this.href)}catch(e){};return false;">[YouTube Video]</a>'
    );
    // Color & size tags
    s = s.replace(
      /\[color=(#?[a-zA-Z0-9]+)\]([\s\S]*?)\[\/color\]/gi,
      '<span style="color:$1;">$2</span>'
    );
    s = s.replace(/\[size=(\d+)\]([\s\S]*?)\[\/size\]/gi, "");
    // Table tags (Steam workshop uses these sometimes)
    s = s.replace(/\[table\]/gi, '<table class="bb-table">');
    s = s.replace(/\[\/table\]/gi, "</table>");
    s = s.replace(/\[tr\]/gi, "<tr>");
    s = s.replace(/\[\/tr\]/gi, "</tr>");
    s = s.replace(/\[td\]/gi, "<td>");
    s = s.replace(/\[\/td\]/gi, "</td>");
    s = s.replace(/\[th\]/gi, "<th>");
    s = s.replace(/\[\/th\]/gi, "</th>");
    // Quote
    s = s.replace(
      /\[quote(?:=[^\]]*)?\]([\s\S]*?)\[\/quote\]/gi,
      '<blockquote class="bb-quote">$1</blockquote>'
    );
    // Strip any remaining unknown BBCode tags
    s = s.replace(
      /\[\/?(?:olist|expand|previewyoutube|sharedfile|workshop)[^\]]*\]/gi,
      ""
    );
    // Newlines
    s = s.replace(/\r?\n/g, "<br>");
    return s;
  }

  function stripBBCode(str) {
    if (!str) return "";
    return fixMojibake(str)
      .replace(/\[\/?[^\]]+\]/g, "")
      .replace(/\s+/g, " ")
      .replace(/^\s+|\s+$/g, "");
  }

  function saveWorkshopCache(items) {
    try {
      localStorage.setItem(
        workshopBrowseCacheKey,
        JSON.stringify({ timestamp: Date.now(), items: items })
      );
    } catch (e) {}
  }

  function loadWorkshopCache() {
    try {
      var cached = localStorage.getItem(workshopBrowseCacheKey);
      if (!cached) return null;
      var data = JSON.parse(cached);
      return data.items || null;
    } catch (e) {
      return null;
    }
  }

  var externalBridge = null;
  function getExternal() {
    if (externalBridge) return externalBridge;
    try {
      if (
        window.chrome &&
        window.chrome.webview &&
        window.chrome.webview.hostObjects
      ) {
        var rawBridge = window.chrome.webview.hostObjects.sync.external;
        externalBridge = new Proxy(
          {},
          {
            get: function (_, name) {
              return function () {
                var args = [];
                for (var i = 0; i < arguments.length; i++)
                  args.push(arguments[i]);
                rawBridge.__request = JSON.stringify({
                  name: String(name),
                  args: args,
                });
                return rawBridge.__response;
              };
            },
          }
        );
        return externalBridge;
      }
    } catch (e) {}
    try {
      if (window.external) {
        externalBridge = window.external;
        return externalBridge;
      }
    } catch (e) {
      return null;
    }
    return null;
  }
  window.getExternal = getExternal;

  function callBridgeAsync(name, arg, done) {
    var ex = getExternal();
    var hasArg = arg !== undefined && arg !== null;
    var id = -1;
    try {
      if (ex && ex.callAsync)
        id = hasArg ? ex.callAsync(name, arg) : ex.callAsync(name);
    } catch (e) {
      id = -1;
    }
    if (typeof id !== "number" || id < 0) {
      var value = null;
      try {
        value = hasArg ? ex[name](arg) : ex[name]();
      } catch (e2) {
        value = null;
      }
      setTimeout(function () {
        done(value);
      }, 0);
      return;
    }
    var timer = setInterval(function () {
      var result;
      try {
        result = ex.asyncResult(id);
      } catch (e3) {
        result = "__gone";
      }
      if (result === "__pending") return;
      clearInterval(timer);
      done(result === "__gone" ? null : result);
    }, 50);
  }
  window.callBridgeAsync = callBridgeAsync;

  var gearBtn = document.getElementById("gearBtn");
  var launchDropdown = document.getElementById("launchDropdown");

  function setLaunchDropdownOpen(open) {
    if (!gearBtn || !launchDropdown) return;
    launchDropdown.classList.toggle("open", open);
    gearBtn.classList.toggle("open", open);
    gearBtn.setAttribute("aria-expanded", open ? "true" : "false");
  }

  if (gearBtn && launchDropdown) {
    gearBtn.onclick = function (e) {
      e.stopPropagation();
      setLaunchDropdownOpen(!launchDropdown.classList.contains("open"));
    };
    launchDropdown.onclick = function (e) {
      e.stopPropagation();
    };
  }

  document.addEventListener("click", function () {
    if (launchDropdown && launchDropdown.classList.contains("open")) {
      setLaunchDropdownOpen(false);
    }
  });

  document.addEventListener("keydown", function (e) {
    if (
      e.key === "Escape" &&
      launchDropdown &&
      launchDropdown.classList.contains("open")
    ) {
      setLaunchDropdownOpen(false);
      gearBtn.focus();
    }
  });

  try {
    var ver =
      getExternal() && getExternal().getVersion && getExternal().getVersion();
    if (ver) {
      var vd = document.getElementById("versionDisplay");
      if (vd) vd.textContent = "v" + ver;
      var sv = document.getElementById("settingsVersion");
      if (sv) sv.textContent = "v" + ver;
    }
  } catch (e) {}

  try {
    var stored =
      getExternal() &&
      getExternal().readPlayerName &&
      getExternal().readPlayerName();
    if (stored && playerName) playerName.value = stored;
  } catch (e) {}

  var LAUNCH_OPTION_DVARS = {
    nointro: "boiii_skipIntro",
    nocinematics: "boiii_skipCinematics",
    noforestcinematic: "boiii_skipForestCinematic",
    fulllogs: "boiii_fullLogs",
    cheats: "boiii_allowCheats",
    ultrawide: "boiii_ultrawide",
  };
  var SETTING_DVARS = {
    skipIntro: "boiii_skipIntro",
    skipAllIntros: "boiii_skipCinematics",
    xpBar: "boiii_xpBar",
  };

  function saveLaunchOptions() {
    var selected = window.getSelectedLaunchOption();
    try {
      localStorage.setItem("boiii_launch_options", selected);
    } catch (e) {}
    try {
      var ex = getExternal();
      if (ex && ex.saveLaunchOptions) ex.saveLaunchOptions(selected);
    } catch (e) {}
  }

  function showGameDvar(dvar, enabled) {
    for (var i = 0; i < launchOptionCards.length; i++) {
      var opt = (
        launchOptionCards[i].getAttribute("data-option") || ""
      ).toLowerCase();
      if (LAUNCH_OPTION_DVARS[opt] !== dvar) continue;
      if (enabled) launchOptionCards[i].classList.add("active");
      else launchOptionCards[i].classList.remove("active");
    }
    for (var key in SETTING_DVARS) {
      if (SETTING_DVARS[key] !== dvar) continue;
      setSetting(key, enabled);
    }
    applySettingsToUI();
  }

  function setTextPalette(value) {
    try {
      var ex = getExternal();
      if (ex && ex.setGameSetting)
        ex.setGameSetting("boiii_textPalette", value);
    } catch (e) {}
    setSetting("textPalette", value);
    applySettingsToUI();
  }

  function applyGameDvars(settings) {
    if (settings.boiii_textPalette !== undefined) {
      setSetting("textPalette", settings.boiii_textPalette);
      applySettingsToUI();
    }
    for (var opt in LAUNCH_OPTION_DVARS) {
      var value = settings[LAUNCH_OPTION_DVARS[opt]];
      if (value !== undefined)
        showGameDvar(LAUNCH_OPTION_DVARS[opt], value === "1");
    }
    for (var key in SETTING_DVARS) {
      if (settings[SETTING_DVARS[key]] !== undefined)
        showGameDvar(SETTING_DVARS[key], settings[SETTING_DVARS[key]] === "1");
    }
    updateLaunchOptionCount();
    saveLaunchOptions();
  }

  function refreshGameDvars() {
    try {
      var ex = getExternal();
      var json = ex && ex.getGameSettings && ex.getGameSettings();
      if (json)
        applyGameDvars(typeof json === "string" ? JSON.parse(json) : json);
    } catch (e) {}
  }

  function setGameDvar(dvar, enabled) {
    try {
      var ex = getExternal();
      if (ex && ex.setGameSetting) ex.setGameSetting(dvar, enabled ? "1" : "0");
    } catch (e) {}
    showGameDvar(dvar, enabled);
    updateLaunchOptionCount();
    saveLaunchOptions();
  }

  try {
    var storedOpts = null;
    try {
      var exOpts = getExternal();
      if (exOpts && exOpts.readLaunchOptions)
        storedOpts = exOpts.readLaunchOptions();
    } catch (e) {}
    if (storedOpts === null || storedOpts === undefined) {
      try {
        storedOpts = localStorage.getItem("boiii_launch_options");
      } catch (e) {}
    }
    if (storedOpts !== null && storedOpts !== undefined) {
      var rawParts = (storedOpts || "").split(" ");
      var parts = [];
      for (var pi = 0; pi < rawParts.length; pi++) {
        var trimmed = (rawParts[pi] || "")
          .toLowerCase()
          .replace(/^\s+|\s+$/g, "");
        if (trimmed) parts.push(trimmed);
      }
      for (var i = 0; i < launchOptionCards.length; i++) {
        var optVal = (
          launchOptionCards[i].getAttribute("data-option") || ""
        ).toLowerCase();
        var legacyOptVal = (
          launchOptionCards[i].getAttribute("data-option-legacy") || ""
        ).toLowerCase();
        for (var j = 0; j < parts.length; j++) {
          if (optVal && (optVal === parts[j] || legacyOptVal === parts[j])) {
            launchOptionCards[i].classList.add("active");
            break;
          }
        }
      }
    }
  } catch (e) {}

  try {
    var ex0 = getExternal();
    if (ex0 && ex0.getGamePath) {
      var gp = ex0.getGamePath();
      if (gp) {
        var cpd = document.getElementById("currentPathDisplay");
        if (cpd) cpd.textContent = gp;
        var spd = document.getElementById("settingsPathDisplay");
        if (spd) spd.textContent = gp;
      }
    }
  } catch (e) {}

  window.getPlayerName = function () {
    if (!playerName) return "";
    return (playerName.value || "").replace(/^\s+|\s+$/g, "");
  };

  (function () {
    var saveTimer = null;
    function saveName() {
      var name = (playerName.value || "").replace(/^\s+|\s+$/g, "");
      if (name) {
        try {
          getExternal().savePlayerName(name);
        } catch (e) {}
      }
    }
    if (playerName) {
      playerName.addEventListener("input", function () {
        if (saveTimer) clearTimeout(saveTimer);
        saveTimer = setTimeout(saveName, 500);
      });
      playerName.addEventListener("blur", function () {
        if (saveTimer) {
          clearTimeout(saveTimer);
          saveTimer = null;
        }
        saveName();
      });
    }
  })();

  var launchOptionCount = document.getElementById("launchOptionCount");
  function updateLaunchOptionCount() {
    if (!launchOptionCount) return;
    var n = 0;
    for (var i = 0; i < launchOptionCards.length; i++) {
      if (launchOptionCards[i].classList.contains("active")) n++;
    }
    launchOptionCount.textContent = n > 0 ? String(n) : "";
    launchOptionCount.className = "gear-btn-count" + (n > 0 ? " visible" : "");
  }

  window.getSelectedLaunchOption = function () {
    var selected = [];
    for (var i = 0; i < launchOptionCards.length; i++) {
      if (launchOptionCards[i].classList.contains("active")) {
        var opt = launchOptionCards[i].getAttribute("data-option") || "";
        if (opt) selected.push(opt);
      }
    }
    return selected.join(" ");
  };

  for (var oi = 0; oi < launchOptionCards.length; oi++) {
    (function (card) {
      card.onclick = function (e) {
        e.stopPropagation();
        card.classList.toggle("active");
        var dvar =
          LAUNCH_OPTION_DVARS[
            (card.getAttribute("data-option") || "").toLowerCase()
          ];
        if (dvar) setGameDvar(dvar, card.classList.contains("active"));
        updateLaunchOptionCount();
        saveLaunchOptions();
      };
    })(launchOptionCards[oi]);
  }

  updateLaunchOptionCount();

  var navBtns = document.querySelectorAll(".nav-btn");
  var pages = document.querySelectorAll(".page");
  var activePage = "main";

  var navItems = document.querySelector(".nav-items");
  var navIndicator = document.createElement("span");
  navIndicator.className = "nav-indicator";
  navItems.appendChild(navIndicator);
  function moveNavIndicator() {
    var btn = navItems.querySelector(".nav-btn.active");
    if (!btn) return;
    var y = btn.offsetTop + (btn.offsetHeight - navIndicator.offsetHeight) / 2;
    navIndicator.style.transform = "translateY(" + y + "px)";
  }
  window.addEventListener("resize", moveNavIndicator);
  window.addEventListener("load", moveNavIndicator);
  moveNavIndicator();

  function setPage(targetPage) {
    activePage = targetPage;
    document.body.setAttribute("data-page", targetPage);
    if (window.launcherEmbers) window.launcherEmbers.wake();
    for (var j = 0; j < navBtns.length; j++) {
      navBtns[j].classList.remove("active");
      if (navBtns[j].getAttribute("data-page") === targetPage)
        navBtns[j].classList.add("active");
    }
    moveNavIndicator();
    for (var k = 0; k < pages.length; k++) {
      pages[k].classList.remove("active");
    }
    var targetEl = document.getElementById(targetPage + "Page");
    if (targetEl) targetEl.classList.add("active");

    if (targetPage === "library") {
      if (!modsInitialized) refreshModsGrid();
      loadUnfinishedDownloads();
    }

    if (
      targetPage === "workshop" &&
      workshopBrowseItems.length === 0 &&
      !workshopBrowseLoading
    ) {
      try {
        var exP = getExternal();
        if (exP && exP.workshopGetBrowseState) {
          var stateJson = exP.workshopGetBrowseState();
          if (stateJson) {
            var state =
              typeof stateJson === "string" ? JSON.parse(stateJson) : stateJson;
            if (state && Array.isArray(state.items) && state.items.length > 0) {
              workshopBrowseItems = state.items;
              workshopBrowseMode = state.mode || "browse";
              workshopBrowseSearchTerm =
                workshopBrowseMode === "search" ? state.query || "" : "";
              workshopBrowseError = state.error || "";
              renderWorkshopBrowse();
            }
          }
        }
      } catch (e) {}
      loadWorkshopBrowse(1);
    }
  }

  for (var ni = 0; ni < navBtns.length; ni++) {
    (function (btn) {
      btn.onclick = function () {
        setPage(btn.getAttribute("data-page"));
      };
    })(navBtns[ni]);
  }

  var navLogo = document.querySelector(".nav-logo");
  if (navLogo) {
    navLogo.onclick = function () {
      setPage("main");
    };
  }

  function formatSize(bytes) {
    if (bytes > 1073741824) return (bytes / 1073741824).toFixed(2) + " GB";
    if (bytes > 1048576) return (bytes / 1048576).toFixed(1) + " MB";
    if (bytes > 1024) return (bytes / 1024).toFixed(0) + " KB";
    return bytes + " B";
  }

  function lookupMissingSizes(items, onResult) {
    var ex = getExternal();
    if (!ex || !ex.workshopGetSize) return;
    var pending = [];
    for (var i = 0; i < items.length; i++) {
      if (!(parseInt(items[i].file_size, 10) > 0)) pending.push(items[i]);
    }
    var tries = 0;
    function poll() {
      var still = [];
      for (var j = 0; j < pending.length; j++) {
        var result = "";
        try {
          result = String(ex.workshopGetSize(String(pending[j].id)) || "");
        } catch (e) {}
        if (result === "") {
          still.push(pending[j]);
        } else {
          pending[j].file_size = parseInt(result, 10) || 0;
          onResult(pending[j]);
        }
      }
      pending = still;
      if (pending.length === 0) return;
      if (++tries < 30) {
        setTimeout(poll, 700);
      } else {
        for (var k = 0; k < pending.length; k++) onResult(pending[k]);
      }
    }
    if (pending.length > 0) poll();
  }

  var toastHost = null;
  function showToast(text) {
    if (!toastHost) {
      toastHost = document.createElement("div");
      toastHost.className = "toast-host";
      document.body.appendChild(toastHost);
    }
    var toast = document.createElement("div");
    toast.className = "toast";
    toast.textContent = text;
    toastHost.appendChild(toast);
    setTimeout(function () {
      toast.className = "toast leaving";
      setTimeout(function () {
        if (toast.parentNode) toast.parentNode.removeChild(toast);
      }, 300);
    }, 2600);
  }
  window.showToast = showToast;

  function initAccent(prefix, defaultValue, label) {
    var preset = document.getElementById(prefix + "Preset");
    var hex = document.getElementById(prefix + "Hex");
    var swatch = document.getElementById(prefix + "Swatch");
    var apply = document.getElementById(prefix + "Apply");
    if (!preset || !hex || !swatch || !apply) return;

    function normalize(value) {
      if (value === "default" && defaultValue === "default") return value;
      var match = /^#?([0-9a-f]{6})$/i.exec(
        String(value).replace(/^\s+|\s+$/g, "")
      );
      return match ? "#" + match[1].toUpperCase() : null;
    }

    function display(value) {
      preset.value = "custom";
      for (var i = 0; i < preset.options.length; i++) {
        if (preset.options[i].value === value) {
          preset.value = value;
          break;
        }
      }
      preset.style.color = value === "default" ? "" : value;
      hex.value = value === "default" ? "" : value;
      swatch.style.backgroundColor = value === "default" ? "" : value;
    }

    var saved = defaultValue;
    try {
      var bridge = getExternal();
      if (bridge)
        saved =
          normalize(
            prefix === "consoleAccent"
              ? bridge.readConsoleAccent()
              : bridge.readMenuAccent()
          ) || saved;
    } catch (e) {}
    display(saved);

    function save(value) {
      var color = normalize(value);
      if (!color) {
        showToast("Enter a six-digit hex colour, such as #A855F7");
        return;
      }
      try {
        var ex = getExternal();
        if (
          ex &&
          String(
            prefix === "consoleAccent"
              ? ex.saveConsoleAccent(color)
              : ex.saveMenuAccent(color)
          ) === "ok"
        ) {
          saved = color;
          display(color);
          showToast(label + " saved");
          return;
        }
      } catch (e) {}
      display(saved);
      showToast("Couldn't save " + label.toLowerCase());
    }

    preset.addEventListener("change", function () {
      if (preset.value === "custom") {
        hex.focus();
        hex.select();
      } else {
        save(preset.value);
      }
    });
    apply.addEventListener("click", function () {
      save(hex.value);
    });
    hex.addEventListener("keydown", function (event) {
      if (event.keyCode === 13) {
        event.preventDefault();
        save(hex.value);
      }
    });
  }

  initAccent("consoleAccent", "#FF6E1F", "Console accent");
  initAccent("menuAccent", "default", "Menu highlight");

  (function initScoreboardColors() {
    var keys = ["Accent", "Background", "Row", "Text", "Stats"],
      resetters = [];
    function normalize(value) {
      var match = /^#?([0-9a-f]{6})$/i.exec(
        String(value).replace(/^\s+|\s+$/g, "")
      );
      return match ? "#" + match[1].toUpperCase() : null;
    }
    keys.forEach(function (key) {
      var preset = document.getElementById("score" + key + "Preset"),
        hex = document.getElementById("score" + key + "Hex"),
        swatch = document.getElementById("score" + key + "Swatch"),
        apply = document.getElementById("score" + key + "Apply");
      if (!preset || !hex || !swatch || !apply) return;
      var saved = "";
      function display(value) {
        preset.value = "custom";
        for (var i = 0; i < preset.options.length; i++)
          if (preset.options[i].value === value) {
            preset.value = value;
            break;
          }
        preset.style.color = value || "";
        hex.value = value;
        swatch.style.backgroundColor = value || "transparent";
      }
      try {
        saved = normalize(getExternal().readScoreboardColor(key)) || "";
      } catch (e) {}
      display(saved);
      function save(value, quiet) {
        var color = value === "" ? "" : normalize(value);
        if (color === null) {
          showToast("Enter a six-digit HEX colour");
          return false;
        }
        try {
          if (String(getExternal().saveScoreboardColor(key, color)) === "ok") {
            saved = color;
            display(color);
            if (!quiet) showToast("Scoreboard colour saved");
            return true;
          }
        } catch (e) {}
        display(saved);
        if (!quiet) showToast("Could not save scoreboard colour");
        return false;
      }
      preset.addEventListener("change", function () {
        if (preset.value === "custom") {
          hex.focus();
          hex.select();
        } else save(preset.value);
      });
      apply.addEventListener("click", function () {
        save(hex.value);
      });
      hex.addEventListener("keydown", function (e) {
        if (e.keyCode === 13) {
          e.preventDefault();
          save(hex.value);
        }
      });
      resetters.push(function () {
        return save("", true);
      });
    });
    var reset = document.getElementById("scoreboardReset");
    if (reset)
      reset.addEventListener("click", function () {
        var ok = true;
        resetters.forEach(function (fn) {
          if (!fn()) ok = false;
        });
        showToast(
          ok
            ? "Stock scoreboard colours restored"
            : "Some colours could not be reset"
        );
      });
  })();

  function showMessage(title, body) {
    var pop = document.getElementById("messagePopup");
    if (!pop) return;
    var t = document.getElementById("messagePopupTitle");
    var b = document.getElementById("messagePopupBody");
    if (t) t.textContent = title || "Message";
    if (b) b.textContent = body || "";
    pop.classList.add("active");
  }

  function showConfirm(title, body, onConfirm, confirmLabel) {
    var popup = document.getElementById("confirmPopup");
    if (!popup) return;
    var t = document.getElementById("confirmPopupTitle");
    var b = document.getElementById("confirmPopupBody");
    if (t) t.textContent = title || "Confirm";
    if (b) b.innerHTML = body || "";
    document.getElementById("confirmPopupConfirm").textContent =
      confirmLabel || "Confirm";
    popup.classList.add("active");
    var done = false;
    function close() {
      if (done) return;
      done = true;
      popup.classList.remove("active");
    }
    document.getElementById("confirmPopupCancel").onclick = function () {
      close();
    };
    document.getElementById("confirmPopupConfirm").onclick = function () {
      close();
      if (typeof onConfirm === "function") onConfirm();
    };
    var cClose = popup.querySelector(".popup-close");
    if (cClose) cClose.onclick = close;
    popup.onclick = function (e) {
      if (e.target === popup) close();
    };
  }

  function hideMessagePopup() {
    var pop = document.getElementById("messagePopup");
    if (pop) pop.classList.remove("active");
  }

  document.getElementById("messagePopupOk").onclick = hideMessagePopup;
  document.getElementById("messagePopup").onclick = function (e) {
    if (e.target === document.getElementById("messagePopup"))
      hideMessagePopup();
  };
  var msgClose = document.querySelector("#messagePopup .popup-close");
  if (msgClose) msgClose.onclick = hideMessagePopup;

  var PAUSE_ICON =
    '<svg viewBox="0 0 24 24"><path d="M9 6v12M15 6v12" /></svg>';
  var RESUME_ICON =
    '<svg viewBox="0 0 24 24"><path d="M8 5.5v13l10-6.5z" /></svg>';
  var progressDetails = document.getElementById("progressDetails");
  var progressHideTimer = null;

  function scheduleProgressHide(ms) {
    if (progressHideTimer) clearTimeout(progressHideTimer);
    progressHideTimer = setTimeout(function () {
      progressHideTimer = null;
      hideProgress();
    }, ms);
  }

  function cancelProgressHide() {
    if (progressHideTimer) {
      clearTimeout(progressHideTimer);
      progressHideTimer = null;
    }
  }

  function setProgressState(state) {
    progressFooter.className =
      "progress-footer active" + (state ? " is-" + state : "");
  }

  function showProgress(message, percent, details) {
    cancelProgressHide();
    progressInfo.textContent = message || "";
    if (progressDetails) progressDetails.textContent = details || "";
    var pf = document.getElementById("progressFill");
    if (percent <= 0) {
      if (pf && !pf.classList.contains("indeterminate"))
        pf.classList.add("indeterminate");
      progressPercent.textContent = "";
    } else {
      if (pf && pf.classList.contains("indeterminate")) {
        pf.classList.remove("indeterminate");
        pf.style.transform = "";
      }
      progressFill.style.width = percent + "%";
      progressPercent.textContent = percent.toFixed(1) + "%";
    }
    if (!progressFooter.classList.contains("active")) setProgressState("");
  }

  function hideProgress() {
    cancelProgressHide();
    progressFooter.className = "progress-footer";
  }

  function cancelWorkshopPoll() {
    if (_workshopBrowsePollInterval) {
      clearInterval(_workshopBrowsePollInterval);
      _workshopBrowsePollInterval = null;
    }
    workshopBrowseLoading = false;
  }

  function getWorkshopBrowseState() {
    try {
      var ex = getExternal();
      if (!ex || !ex.workshopGetBrowseState) return null;
      var stateJson = ex.workshopGetBrowseState();
      if (!stateJson) return null;
      var state =
        typeof stateJson === "string" ? JSON.parse(stateJson) : stateJson;
      if (!state || !Array.isArray(state.items)) return null;
      return state;
    } catch (e) {
      return null;
    }
  }

  function syncWorkshopBrowseState(state) {
    if (!state) return;
    workshopBrowseLoading = !!state.loading;
    workshopBrowseMode = state.mode || "browse";
    workshopBrowseSearchTerm =
      workshopBrowseMode === "search" ? state.query || "" : "";
    workshopBrowseError = state.error || "";
    workshopBrowseSource = state.source || "none";
    workshopBrowseItems = Array.isArray(state.items) ? state.items : [];
  }

  function workshopBrowseSort() {
    var sort = workshopFilterSelect ? workshopFilterSelect.value : "";
    return sort === "mostsubs" || sort === "trendweek" ? sort : "mostrecent";
  }

  function loadWorkshopBrowse(page) {
    cancelWorkshopPoll();
    if (workshopBrowseFetchedSort !== workshopBrowseSort()) {
      workshopBrowseItems = [];
    }
    workshopBrowseFetchedSort = workshopBrowseSort();
    workshopBrowseLoading = true;
    workshopBrowseMode = "browse";
    workshopBrowseError = "";
    workshopBrowseSource = "none";
    workshopBrowseCurrentPage = page || 1;
    workshopBrowseSearchTerm = "";
    if (workshopBrowseItems.length === 0) showWorkshopLoading();
    try {
      var ex = getExternal();
      if (ex && ex.workshopBrowse) {
        ex.workshopBrowse(workshopBrowseCurrentPage, workshopBrowseFetchedSort);
        pollWorkshopBrowseResults();
      } else {
        workshopBrowseLoading = false;
        showWorkshopEmpty("Workshop browsing is not available.");
      }
    } catch (e) {
      workshopBrowseLoading = false;
      showWorkshopEmpty("Workshop browsing failed to start.");
    }
  }

  function loadWorkshopSearch(query) {
    if (!query || !query.replace(/^\s+|\s+$/g, "")) return;
    var normalizedQuery = query.replace(/^\s+|\s+$/g, "");
    cancelWorkshopPoll();
    workshopBrowseLoading = true;
    workshopBrowseMode = "search";
    workshopBrowseError = "";
    workshopBrowseSource = "none";
    workshopBrowseSearchTerm = normalizedQuery;
    workshopBrowseCurrentPage = 1;
    showWorkshopLoading();
    try {
      var ex = getExternal();
      if (ex && ex.workshopSearch) {
        ex.workshopSearch(normalizedQuery);
        pollWorkshopBrowseResults();
      } else {
        workshopBrowseLoading = false;
        showWorkshopEmpty("Workshop search is not available.");
      }
    } catch (e) {
      workshopBrowseLoading = false;
      showWorkshopEmpty("Workshop search failed to start.");
    }
  }

  function pollWorkshopBrowseResults() {
    if (_workshopBrowsePollInterval) {
      clearInterval(_workshopBrowsePollInterval);
      _workshopBrowsePollInterval = null;
    }
    var pollCount = 0;
    var maxPolls = 400;
    var lastRenderKey = "";

    var pollInterval = setInterval(function () {
      pollCount++;
      _workshopBrowsePollInterval = pollInterval;

      var state = getWorkshopBrowseState();
      if (state) {
        syncWorkshopBrowseState(state);

        var renderKey = [
          state.requestToken || 0,
          workshopBrowseLoading ? 1 : 0,
          workshopBrowseMode,
          workshopBrowseSearchTerm,
          workshopBrowseSource,
          workshopBrowseError,
          workshopBrowseItems.length,
        ].join("|");

        if (renderKey !== lastRenderKey) {
          lastRenderKey = renderKey;
          if (workshopBrowseItems.length > 0 || !workshopBrowseLoading) {
            renderWorkshopBrowse();
          }
        }

        if (!workshopBrowseLoading) {
          clearInterval(pollInterval);
          _workshopBrowsePollInterval = null;
          renderWorkshopBrowse();
          return;
        }
      }

      if (pollCount > maxPolls) {
        clearInterval(pollInterval);
        _workshopBrowsePollInterval = null;
        workshopBrowseLoading = false;
        workshopBrowseError = "Loading workshop items took too long.";
        if (workshopBrowseItems.length > 0) renderWorkshopBrowse();
        else showWorkshopEmpty(workshopBrowseError);
      }
    }, 100);

    _workshopBrowsePollInterval = pollInterval;
  }

  function showWorkshopLoading() {
    if (workshopBrowsePagination)
      workshopBrowsePagination.style.display = "none";
    workshopBrowseGrid.innerHTML =
      '<div class="workshop-loading"><div class="loading-spinner"></div><span>Loading workshop items...</span></div>';
  }

  function showWorkshopEmpty(message) {
    workshopBrowseGrid.innerHTML =
      '<div class="workshop-browse-empty"><div class="workshop-browse-empty-icon">\u2715</div><div>' +
      escapeHtml(message || "No items found") +
      "</div></div>";
    if (workshopBrowsePagination)
      workshopBrowsePagination.style.display = "none";
  }

  function showErrorOrCache(errorMessage) {
    workshopBrowseError = errorMessage || "";
    if (workshopBrowseItems.length > 0) renderWorkshopBrowse();
    else showWorkshopEmpty(workshopBrowseError);
  }

  function renderWorkshopBrowse() {
    workshopBrowseGrid.innerHTML = "";
    var nonArchive = [];
    for (var ai = 0; ai < workshopBrowseItems.length; ai++) {
      var item = workshopBrowseItems[ai];
      if (
        item.title &&
        (item.title.indexOf("**ARCHIVE**") !== -1 ||
          item.title.indexOf("ARCHIVE") === 0)
      )
        continue;
      if (
        item.description &&
        item.description.indexOf("THIS MAP IS AN ARCHIVE") !== -1
      )
        continue;
      nonArchive.push(item);
    }

    var filteredItems = nonArchive;
    if (
      workshopBrowseMode !== "search" &&
      workshopBrowseSearchTerm.length > 0
    ) {
      var term = workshopBrowseSearchTerm
        .toLowerCase()
        .replace(/^\s+|\s+$/g, "");
      var searched = [];
      for (var si = 0; si < nonArchive.length; si++) {
        var it = nonArchive[si];
        var titleMatch =
          it.title && it.title.toLowerCase().indexOf(term) !== -1;
        var descMatch =
          it.description && it.description.toLowerCase().indexOf(term) !== -1;
        var idMatch = it.id && String(it.id).toLowerCase().indexOf(term) !== -1;
        if (titleMatch || descMatch || idMatch) searched.push(it);
      }
      filteredItems = searched;
    }

    var typeFilter = workshopTypeSelect ? workshopTypeSelect.value : "";
    var modeFilter = workshopModeSelect ? workshopModeSelect.value : "";
    if (typeFilter || modeFilter) {
      filteredItems = filteredItems.filter(function (item) {
        var tags = item.tags || [];
        return (
          (!typeFilter || tags.indexOf(typeFilter) !== -1) &&
          (!modeFilter || tags.indexOf(modeFilter) !== -1)
        );
      });
    }

    var sortMode = workshopFilterSelect
      ? workshopFilterSelect.value
      : "mostrecent";
    if (sortMode === "mostsubs") {
      filteredItems = filteredItems.slice(0).sort(function (a, b) {
        return (parseInt(b.subs, 10) || 0) - (parseInt(a.subs, 10) || 0);
      });
    } else if (sortMode === "trend") {
      filteredItems = filteredItems.slice(0).sort(function (a, b) {
        var rA = parseInt(a.starRating, 10) || 0;
        var rB = parseInt(b.starRating, 10) || 0;
        if (rB !== rA) return rB - rA;
        return (parseInt(b.subs, 10) || 0) - (parseInt(a.subs, 10) || 0);
      });
    } else if (sortMode === "oldest") {
      filteredItems = filteredItems.slice(0).reverse();
    } else if (sortMode === "alphabetical") {
      filteredItems = filteredItems.slice(0).sort(function (a, b) {
        var ta = (a.title || "").toLowerCase();
        var tb = (b.title || "").toLowerCase();
        return ta < tb ? -1 : ta > tb ? 1 : 0;
      });
    }

    if (!filteredItems || filteredItems.length === 0) {
      if (workshopBrowseError) {
        showWorkshopEmpty(workshopBrowseError);
        return;
      }
      showWorkshopEmpty(
        workshopBrowseMode === "search"
          ? "No items match your search"
          : "No workshop items available"
      );
      return;
    }

    var totalPages =
      Math.ceil(filteredItems.length / workshopBrowseItemsPerPage) || 1;
    if (workshopBrowseCurrentPage < 1) workshopBrowseCurrentPage = 1;
    if (workshopBrowseCurrentPage > totalPages)
      workshopBrowseCurrentPage = totalPages;

    var start = (workshopBrowseCurrentPage - 1) * workshopBrowseItemsPerPage;
    var end = Math.min(
      start + workshopBrowseItemsPerPage,
      filteredItems.length
    );

    for (var i = start; i < end; i++) {
      var it = filteredItems[i];
      var card = document.createElement("div");
      card.className = "workshop-item-card";

      var imageHtml = it.imageUrl
        ? '<div class="workshop-item-image"><img src="' +
          escapeHtml(it.imageUrl) +
          '" alt="" loading="lazy" decoding="async"></div>'
        : '<div class="workshop-item-image"><div class="no-image">No Image</div></div>';

      var rawDesc = stripBBCode(
        (it.description || "").replace(/[\r\n]+/g, " ")
      );
      var desc = rawDesc.substring(0, 90);
      if (rawDesc.length > 90) desc += "...";

      var ratingHtml = "";
      var sr = parseInt(it.starRating, 10) || 0;
      if (sr > 0) {
        var starStr = "";
        for (var s = 0; s < sr; s++) starStr += "\u2605";
        for (var s = sr; s < 5; s++) starStr += "\u2606";
        ratingHtml =
          '<span class="ws-stars ' +
          (sr >= 4 ? "high" : sr >= 3 ? "mid" : "low") +
          '">' +
          starStr +
          "</span>";
      }

      var fSize = parseInt(it.file_size, 10) || 0;
      var fStr = fSize > 0 ? formatSize(fSize) : "";
      var installed = findLibraryItem(it.id);
      var buttonLabel = installed
        ? installed.needsUpdate
          ? "Update"
          : "Installed"
        : "Download";

      var contentHtml =
        '<div class="workshop-item-content">' +
        '<div class="workshop-item-main">' +
        '<div class="workshop-item-title">' +
        escapeHtml(it.title || "Untitled") +
        ratingHtml +
        "</div>" +
        (desc
          ? '<div class="workshop-item-description">' +
            escapeHtml(desc) +
            "</div>"
          : "") +
        '<div class="workshop-item-id">ID: ' +
        escapeHtml(it.id) +
        "</div>" +
        "</div>" +
        '<div class="workshop-item-actions">' +
        '<span class="workshop-item-size" data-size-id="' +
        escapeHtml(it.id) +
        '">' +
        fStr +
        "</span>" +
        '<button type="button" class="workshop-item-button' +
        (installed && !installed.needsUpdate ? " installed" : "") +
        '" data-workshop-id="' +
        escapeHtml(it.id) +
        '">' +
        buttonLabel +
        "</button>" +
        "</div>" +
        "</div>";

      card.innerHTML = imageHtml + contentHtml;

      var cardImg = card.querySelector("img");
      if (cardImg) {
        (function (img) {
          img.onerror = function () {
            this.onerror = null;
            this.parentNode.innerHTML = '<div class="no-image">No Image</div>';
          };
        })(cardImg);
      }

      workshopBrowseGrid.appendChild(card);
    }

    lookupMissingSizes(filteredItems.slice(start, end), function (item) {
      var label = workshopBrowseGrid.querySelector(
        '[data-size-id="' + item.id + '"]'
      );
      if (label && parseInt(item.file_size, 10) > 0)
        label.textContent = formatSize(item.file_size);
    });

    if (workshopBrowsePagination) {
      if (totalPages > 1) {
        workshopBrowsePagination.style.display = "flex";
        workshopBrowsePagination.innerHTML = "";

        var prevBtn = document.createElement("button");
        prevBtn.type = "button";
        prevBtn.className = "btn";
        prevBtn.textContent = "\u2039 Prev";
        prevBtn.disabled = workshopBrowseCurrentPage <= 1;
        prevBtn.onclick = function () {
          if (workshopBrowseCurrentPage > 1) {
            workshopBrowseCurrentPage--;
            renderWorkshopBrowse();
            workshopBrowseGrid.scrollIntoView();
          }
        };
        workshopBrowsePagination.appendChild(prevBtn);

        var pages2 = [];
        if (totalPages <= 7) {
          for (var p = 1; p <= totalPages; p++) pages2.push(p);
        } else {
          pages2.push(1);
          if (workshopBrowseCurrentPage > 4) pages2.push("...");
          var rangeStart = Math.max(2, workshopBrowseCurrentPage - 2);
          var rangeEnd = Math.min(
            totalPages - 1,
            workshopBrowseCurrentPage + 2
          );
          if (workshopBrowseCurrentPage <= 4)
            rangeEnd = Math.min(totalPages - 1, 5);
          if (workshopBrowseCurrentPage >= totalPages - 3)
            rangeStart = Math.max(2, totalPages - 4);
          for (var p = rangeStart; p <= rangeEnd; p++) pages2.push(p);
          if (workshopBrowseCurrentPage < totalPages - 3) pages2.push("...");
          pages2.push(totalPages);
        }

        for (var pii = 0; pii < pages2.length; pii++) {
          if (pages2[pii] === "...") {
            var dots = document.createElement("span");
            dots.className = "page-ellipsis";
            dots.textContent = "...";
            workshopBrowsePagination.appendChild(dots);
          } else {
            var pageBtn = document.createElement("button");
            pageBtn.type = "button";
            pageBtn.className =
              "btn" +
              (pages2[pii] === workshopBrowseCurrentPage ? " page-active" : "");
            pageBtn.textContent = String(pages2[pii]);
            pageBtn.setAttribute("data-page", pages2[pii]);
            pageBtn.onclick = function () {
              var pg = parseInt(this.getAttribute("data-page"), 10);
              if (pg !== workshopBrowseCurrentPage) {
                workshopBrowseCurrentPage = pg;
                renderWorkshopBrowse();
                workshopBrowseGrid.scrollIntoView();
              }
            };
            workshopBrowsePagination.appendChild(pageBtn);
          }
        }

        var nextBtn = document.createElement("button");
        nextBtn.type = "button";
        nextBtn.className = "btn";
        nextBtn.textContent = "Next \u203A";
        nextBtn.disabled = workshopBrowseCurrentPage >= totalPages;
        nextBtn.onclick = function () {
          if (workshopBrowseCurrentPage < totalPages) {
            workshopBrowseCurrentPage++;
            renderWorkshopBrowse();
            workshopBrowseGrid.scrollIntoView();
          }
        };
        workshopBrowsePagination.appendChild(nextBtn);

        var info = document.createElement("span");
        info.className = "page-info";
        info.textContent = filteredItems.length + " items";
        workshopBrowsePagination.appendChild(info);
      } else {
        workshopBrowsePagination.style.display = "none";
      }
    }
  }

  function showWorkshopModal(item) {
    if (!item) return;
    workshopModalTitle.textContent = item.title || "Untitled";
    if (item.imageUrl) {
      workshopModalImage.innerHTML =
        '<img src="' + escapeHtml(item.imageUrl) + '" alt="">';
      var mImg = workshopModalImage.querySelector("img");
      if (mImg) {
        mImg.onerror = function () {
          this.onerror = null;
          workshopModalImage.innerHTML =
            '<div style="display:flex;align-items:center;justify-content:center;height:100%;color:rgba(200,196,192,0.25);font-size:2rem;">No Image</div>';
        };
      }
    } else {
      workshopModalImage.innerHTML =
        '<div style="display:flex;align-items:center;justify-content:center;height:100%;color:rgba(200,196,192,0.25);font-size:2rem;">No Image</div>';
    }

    var modalRatingHtml =
      '<span style="color:rgba(200,196,192,0.5);">N/A</span>';
    var mSr = parseInt(item.starRating, 10) || 0;
    if (mSr > 0) {
      var mStars = "";
      for (var ms = 0; ms < mSr; ms++) mStars += "\u2605";
      for (var ms = mSr; ms < 5; ms++) mStars += "\u2606";
      var mColor =
        mSr >= 4
          ? "rgba(34,197,94,0.9)"
          : mSr >= 3
            ? "rgba(250,204,21,0.9)"
            : "rgba(239,68,68,0.9)";
      modalRatingHtml =
        '<span style="color:' +
        mColor +
        ';">' +
        mStars +
        " (" +
        mSr +
        "/5)</span>";
    } else {
      modalRatingHtml =
        '<span style="color:rgba(200,196,192,0.45);">Not enough ratings</span>';
    }

    var modalSubsHtml = "";
    var mSubs = parseInt(item.subs, 10) || 0;
    var mFavs = parseInt(item.favorites, 10) || 0;
    if (mSubs > 0 || mFavs > 0) {
      modalSubsHtml =
        '<div class="workshop-modal-info-item">' +
        '<div class="workshop-modal-info-label">Popularity</div>' +
        '<div class="workshop-modal-info-value">' +
        (mSubs > 0 ? mSubs.toLocaleString() + " subs" : "") +
        (mSubs > 0 && mFavs > 0 ? " \u00B7 " : "") +
        (mFavs > 0 ? mFavs.toLocaleString() + " favs" : "") +
        "</div></div>";
    }

    var mSize = parseInt(item.file_size, 10) || 0;
    var modalSizeHtml =
      '<div class="workshop-modal-info-item">' +
      '<div class="workshop-modal-info-label">Size</div>' +
      '<div class="workshop-modal-info-value" data-size-id="' +
      escapeHtml(item.id) +
      '">' +
      (mSize > 0 ? formatSize(mSize) : "Checking...") +
      "</div></div>";

    workshopModalInfo.innerHTML =
      '<div class="workshop-modal-info-item">' +
      '<div class="workshop-modal-info-label">Workshop ID</div>' +
      '<div class="workshop-modal-info-value" style="font-family:Consolas,monospace;">' +
      escapeHtml(item.id || "N/A") +
      "</div>" +
      "</div>" +
      '<div class="workshop-modal-info-item">' +
      '<div class="workshop-modal-info-label">Rating</div>' +
      '<div class="workshop-modal-info-value">' +
      modalRatingHtml +
      "</div>" +
      "</div>" +
      modalSubsHtml +
      modalSizeHtml;

    workshopModalDescription.innerHTML = convertBBCodeToHtml(
      item.description || "No description available."
    );
    workshopModalViewBtn.onclick = function () {
      try {
        getExternal().openUrl(
          "https://steamcommunity.com/sharedfiles/filedetails/?id=" + item.id
        );
      } catch (e) {}
    };
    workshopModalDownloadBtn.onclick = function () {
      hideWorkshopModal();
      startWorkshopDownload(item.id, item.title);
    };
    workshopOverlay.classList.add("active");
    workshopModal.classList.add("active");
    if (!(mSize > 0)) {
      lookupMissingSizes([item], function () {
        var label = workshopModalInfo.querySelector(
          '[data-size-id="' + item.id + '"]'
        );
        if (label)
          label.textContent =
            parseInt(item.file_size, 10) > 0
              ? formatSize(item.file_size)
              : "Unknown";
      });
    }
  }

  function hideWorkshopModal() {
    workshopOverlay.classList.remove("active");
    workshopModal.classList.remove("active");
  }

  if (workshopModalClose) workshopModalClose.onclick = hideWorkshopModal;
  if (workshopOverlay) workshopOverlay.onclick = hideWorkshopModal;
  if (workshopModal)
    workshopModal.onclick = function (e) {
      e.stopPropagation();
    };

  function showLibraryModModal(item) {
    if (!item) return;
    libraryModalTitle.textContent = item.name || item.folder || "Untitled";

    if (item.image && String(item.image).length > 0) {
      libraryModalImage.innerHTML =
        '<img src="' + escapeHtml(item.image) + '" alt="">';
      var mImg = libraryModalImage.querySelector("img");
      if (mImg) {
        mImg.onerror = function () {
          this.onerror = null;
          libraryModalImage.innerHTML =
            '<div style="display:flex;align-items:center;justify-content:center;height:100%;color:rgba(200,196,192,0.25);font-size:2rem;">No Image</div>';
        };
      }
    } else {
      libraryModalImage.innerHTML =
        '<div style="display:flex;align-items:center;justify-content:center;height:100%;color:rgba(200,196,192,0.25);font-size:2rem;">No Image</div>';
    }

    var modalRatingHtml = "";
    var mSr = parseInt(item.starRating, 10) || 0;
    if (mSr > 0) {
      var mStars = "";
      for (var ms = 0; ms < mSr; ms++) mStars += "\u2605";
      for (var ms = mSr; ms < 5; ms++) mStars += "\u2606";
      var mColor =
        mSr >= 4
          ? "rgba(34,197,94,0.9)"
          : mSr >= 3
            ? "rgba(250,204,21,0.9)"
            : "rgba(239,68,68,0.9)";
      modalRatingHtml =
        '<div class="workshop-modal-info-item">' +
        '<div class="workshop-modal-info-label">Rating</div>' +
        '<div class="workshop-modal-info-value"><span style="color:' +
        mColor +
        ';">' +
        mStars +
        " (" +
        mSr +
        "/5)</span></div></div>";
    }

    var modalSubsHtml = "";
    var mSubs = parseInt(item.subs, 10) || 0;
    if (mSubs > 0) {
      modalSubsHtml =
        '<div class="workshop-modal-info-item">' +
        '<div class="workshop-modal-info-label">Subscribers</div>' +
        '<div class="workshop-modal-info-value">' +
        mSubs.toLocaleString() +
        "</div></div>";
    }

    var modalSizeHtml = "";
    var lSz = parseInt(item.localSize, 10) || 0;
    var aSz = parseInt(item.file_size, 10) || 0;
    var mSize = lSz > 0 ? lSz : aSz;
    if (mSize > 0) {
      var sStr = formatSize(mSize);
      modalSizeHtml =
        '<div class="workshop-modal-info-item">' +
        '<div class="workshop-modal-info-label">Size</div>' +
        '<div class="workshop-modal-info-value">' +
        sStr +
        "</div></div>";
    }

    var modalTypeHtml =
      '<div class="workshop-modal-info-item">' +
      '<div class="workshop-modal-info-label">Type</div>' +
      '<div class="workshop-modal-info-value">' +
      escapeHtml(
        (item.type || "mod") + (item.source === "steam" ? " (Steam)" : "")
      ) +
      "</div></div>";

    libraryModalInfo.innerHTML =
      (item.id
        ? '<div class="workshop-modal-info-item">' +
          '<div class="workshop-modal-info-label">Workshop ID</div>' +
          '<div class="workshop-modal-info-value" style="font-family:Consolas,monospace;">' +
          escapeHtml(String(item.id)) +
          "</div></div>"
        : "") +
      modalTypeHtml +
      modalRatingHtml +
      modalSubsHtml +
      modalSizeHtml;

    libraryModalDescription.innerHTML = convertBBCodeToHtml(
      item.description || "No description available."
    );

    if (item.id && String(item.id).length > 0) {
      libraryModalViewBtn.style.display = "";
      libraryModalViewBtn.onclick = function () {
        try {
          getExternal().openUrl(
            "https://steamcommunity.com/sharedfiles/filedetails/?id=" + item.id
          );
        } catch (e) {}
      };
    } else {
      libraryModalViewBtn.style.display = "none";
    }

    libraryModalOpenBtn.onclick = function () {
      if (item.path) {
        try {
          getExternal().openUrl(item.path);
        } catch (e) {}
      }
    };
    if (!item.path) libraryModalOpenBtn.style.display = "none";
    else libraryModalOpenBtn.style.display = "";

    libraryOverlay.classList.add("active");
    libraryModal.classList.add("active");
  }

  function hideLibraryModal() {
    libraryOverlay.classList.remove("active");
    libraryModal.classList.remove("active");
  }

  if (libraryModalClose) libraryModalClose.onclick = hideLibraryModal;
  if (libraryOverlay) libraryOverlay.onclick = hideLibraryModal;
  if (libraryModal)
    libraryModal.onclick = function (e) {
      e.stopPropagation();
    };

  [workshopFilterSelect, workshopTypeSelect, workshopModeSelect].forEach(
    function (select) {
      if (select)
        select.onchange = function () {
          workshopBrowseCurrentPage = 1;
          if (
            workshopBrowseMode === "browse" &&
            workshopBrowseFetchedSort !== workshopBrowseSort()
          ) {
            loadWorkshopBrowse(1);
            return;
          }
          renderWorkshopBrowse();
        };
    }
  );

  if (workshopSearchBtn) {
    workshopSearchBtn.onclick = function () {
      var st = workshopSearchInput
        ? workshopSearchInput.value.replace(/^\s+|\s+$/g, "")
        : "";
      if (!st) {
        workshopBrowseCurrentPage = 1;
        loadWorkshopBrowse(1);
        return;
      }
      loadWorkshopSearch(st);
    };
  }

  if (workshopSearchInput) {
    workshopSearchInput.onkeypress = function (e) {
      if (e.keyCode === 13 || e.key === "Enter") workshopSearchBtn.click();
    };
  }

  if (workshopBrowseRefreshBtn) {
    workshopBrowseRefreshBtn.onclick = function () {
      workshopBrowseSearchTerm = "";
      if (workshopSearchInput) workshopSearchInput.value = "";
      workshopBrowseCurrentPage = 1;
      loadWorkshopBrowse(1);
    };
  }

  if (workshopBrowseClearBtn) {
    workshopBrowseClearBtn.onclick = function () {
      workshopBrowseItems = [];
      workshopBrowseSearchTerm = "";
      workshopBrowseCurrentPage = 1;
      if (workshopSearchInput) workshopSearchInput.value = "";
      try {
        localStorage.removeItem(workshopBrowseCacheKey);
      } catch (e) {}
      loadWorkshopBrowse(1);
    };
  }

  workshopBrowseGrid.addEventListener("click", function (e) {
    var btn = e.target.closest
      ? e.target.closest(".workshop-item-button")
      : null;
    if (!btn) {
      var t = e.target;
      while (t && t !== workshopBrowseGrid) {
        if (t.className && t.className.indexOf("workshop-item-button") !== -1) {
          btn = t;
          break;
        }
        t = t.parentNode;
      }
    }
    if (btn) {
      var id = btn.getAttribute("data-workshop-id");
      if (id) {
        var foundItem = null;
        for (var fi = 0; fi < workshopBrowseItems.length; fi++) {
          if (workshopBrowseItems[fi].id === id) {
            foundItem = workshopBrowseItems[fi];
            break;
          }
        }
        startWorkshopDownload(id, foundItem ? foundItem.title : id);
      }
      e.preventDefault();
      e.stopPropagation();
      return;
    }
    var card = e.target.closest
      ? e.target.closest(".workshop-item-card")
      : null;
    if (!card) {
      var t2 = e.target;
      while (t2 && t2 !== workshopBrowseGrid) {
        if (t2.className && t2.className.indexOf("workshop-item-card") !== -1) {
          card = t2;
          break;
        }
        t2 = t2.parentNode;
      }
    }
    if (card) {
      var cBtn = card.querySelector(".workshop-item-button");
      var cid = cBtn ? cBtn.getAttribute("data-workshop-id") : null;
      if (cid) {
        var found = null;
        for (var fi2 = 0; fi2 < workshopBrowseItems.length; fi2++) {
          if (workshopBrowseItems[fi2].id === cid) {
            found = workshopBrowseItems[fi2];
            break;
          }
        }
        if (found) showWorkshopModal(found);
      }
      e.preventDefault();
      e.stopPropagation();
    }
  });

  function stopWorkshopDownloadCompletely() {
    window._workshopCanceled = true;
    try {
      var ex = getExternal();
      if (ex && ex.workshopCancelDownload) ex.workshopCancelDownload();
    } catch (e) {}
    if (window._workshopPollInterval) {
      clearInterval(window._workshopPollInterval);
      window._workshopPollInterval = null;
    }
    window._workshopIsPaused = false;
    var pauseBtn = document.getElementById("workshopProgressPause");
    var pauseFooter = document.getElementById("progressPause");
    if (pauseBtn) {
      pauseBtn.innerHTML = PAUSE_ICON;
      pauseBtn.title = "Pause";
    }
    if (pauseFooter) {
      pauseFooter.innerHTML = PAUSE_ICON;
      pauseFooter.title = "Pause";
    }
    workshopDownloadBtn.disabled = false;
    workshopProgress.style.display = "none";
    var msgEl = document.getElementById("workshopStatusMessage");
    if (msgEl) {
      msgEl.textContent = "";
      msgEl.style.color = "rgba(249,115,22,0.9)";
    }
    var detEl = document.getElementById("workshopStatusDetails");
    if (detEl) detEl.textContent = "";
    var pctEl = document.getElementById("workshopProgressPercent");
    if (pctEl) pctEl.textContent = "";
    workshopProgressFill.style.width = "0%";
    workshopProgressFill.style.transform = "";
    workshopProgressFill.classList.remove("indeterminate");
    window._wsIndeterminate = false;
    hideProgress();
    setTimeout(refreshModsGrid, 300);
  }

  function findLibraryItem(id) {
    var items = modsItemsCache || [];
    for (var i = 0; i < items.length; i++) {
      if (items[i] && String(items[i].id) === String(id)) return items[i];
    }
    return null;
  }

  function doStartWorkshopDownload(id, displayName, update) {
    try {
      var ex = getExternal();
      if (!ex || !ex.workshopDownload) return;
      var libraryItem = findLibraryItem(id);
      var name = escapeHtml(
        (libraryItem && (libraryItem.name || libraryItem.folder)) ||
          displayName ||
          id
      );
      if (!update && ex.workshopCheckInstalled) {
        var inst = ex.workshopCheckInstalled(String(id));
        if (inst && inst.length > 0) {
          if (libraryItem && libraryItem.needsUpdate) {
            showConfirm(
              "Update available",
              "<strong>" +
                name +
                "</strong> is installed and a newer version is on the Workshop. Update it now?",
              function () {
                doStartWorkshopDownload(id, displayName, true);
              },
              "Update"
            );
          } else {
            showConfirm(
              "Already installed",
              "<strong>" +
                name +
                "</strong> is already installed. Download it again to get the latest version or repair missing files?",
              function () {
                doStartWorkshopDownload(id, displayName, true);
              },
              "Reinstall"
            );
          }
          return;
        }
      }
      var result =
        update && ex.workshopUpdate
          ? ex.workshopUpdate(String(id))
          : ex.workshopDownload(String(id));
      if (String(result) === "Error: busy") {
        attachRunningWorkshopDownload();
        var runningName = runningWorkshopName();
        showConfirm(
          "Download in progress",
          "<strong>" +
            escapeHtml(runningName) +
            "</strong> is still downloading. Stop it and download <strong>" +
            name +
            "</strong> instead?",
          function () {
            stopWorkshopDownloadCompletely();
            setTimeout(function () {
              doStartWorkshopDownload(id, displayName, update);
            }, 300);
          },
          "Switch"
        );
        return;
      }
      if (result && String(result).indexOf("Error:") === 0) {
        showMessage("Workshop", String(result).replace(/^Error:\s*/, ""));
        return;
      }
      trackWorkshopDownload(
        (update ? "Starting update for " : "Starting download for ") +
          (displayName || id) +
          "...",
        id
      );
    } catch (e) {}
  }

  function trackWorkshopDownload(label, id) {
    var msgEl = document.getElementById("workshopStatusMessage");
    var detEl = document.getElementById("workshopStatusDetails");
    var pctEl = document.getElementById("workshopProgressPercent");
    if (msgEl) {
      msgEl.textContent = "Initializing...";
      msgEl.style.color = "rgba(249,115,22,0.9)";
    }
    if (detEl) detEl.textContent = id ? "Workshop ID: " + id : "";
    if (pctEl) pctEl.textContent = "";
    window._lastWorkshopTerminalState = "";
    window._wsMaxProgress = 0;
    window._wsIndeterminate = true;
    workshopProgressFill.style.width = "0%";
    workshopProgressFill.classList.add("indeterminate");
    workshopDownloadBtn.disabled = true;
    showProgress(label, -1);
    if (window._workshopPollInterval) {
      clearInterval(window._workshopPollInterval);
    }
    window._workshopPollInterval = setInterval(pollWorkshopStatus, 500);
  }

  function readWorkshopStatus() {
    try {
      var ex = getExternal();
      var raw = ex && ex.workshopGetStatus ? ex.workshopGetStatus() : "";
      if (!raw) return null;
      return typeof raw === "string" ? JSON.parse(raw) : raw;
    } catch (e) {
      return null;
    }
  }

  function isTerminalWorkshopMessage(message) {
    return /^(Done|Canceled|Error|Already installed)/.test(message || "");
  }

  function attachRunningWorkshopDownload() {
    if (window._workshopPollInterval) return;
    var st = readWorkshopStatus();
    if (
      st &&
      st.active &&
      st.message &&
      !isTerminalWorkshopMessage(st.message)
    ) {
      trackWorkshopDownload(st.message, st.id || "");
    }
  }

  setInterval(attachRunningWorkshopDownload, 2000);

  var libraryDownloadsEl = document.getElementById("libraryDownloads");
  var libraryDownloadsList = document.getElementById("libraryDownloadsList");
  var libraryDownloadsSub = document.getElementById("libraryDownloadsSub");
  var unfinishedDownloads = [];
  var unfinishedLoading = false;
  var DL_ICON =
    '<svg viewBox="0 0 24 24"><path d="M12 4v11M7 10l5 5 5-5M5 20h14" /></svg>';
  var DL_WARN_ICON =
    '<svg viewBox="0 0 24 24"><path d="M12 3 2 20h20L12 3zM12 10v4M12 17h.01" /></svg>';

  function loadUnfinishedDownloads() {
    if (unfinishedLoading) return;
    unfinishedLoading = true;
    callBridgeAsync("workshopListUnfinished", null, function (raw) {
      unfinishedLoading = false;
      try {
        var list = JSON.parse(raw || "[]");
        unfinishedDownloads = Array.isArray(list) ? list : [];
      } catch (e) {
        unfinishedDownloads = [];
      }
      renderLibraryDownloads();
    });
  }

  function renderLibraryDownloads() {
    if (!libraryDownloadsEl || !libraryDownloadsList) return;
    var st = readWorkshopStatus();
    var active =
      st && st.active && st.message && !isTerminalWorkshopMessage(st.message);
    var html = "";
    if (active) {
      var pct = st.progress > 0 ? Math.min(st.progress, 99) : -1;
      html +=
        '<div class="dl-row is-active"><div class="dl-icon">' +
        DL_ICON +
        '</div><div class="dl-main"><div class="dl-name">' +
        escapeHtml(st.message) +
        '</div><div class="dl-bar' +
        (pct < 0 ? " indeterminate" : "") +
        '"><div class="dl-bar-fill" style="width:' +
        (pct < 0 ? 30 : pct) +
        '%"></div></div><div class="dl-meta">' +
        escapeHtml(st.details || "") +
        '</div></div><div class="dl-actions">' +
        '<button type="button" class="btn btn-sm" data-dl-action="' +
        (st.paused ? "resume" : "pause") +
        '">' +
        (st.paused ? "Resume" : "Pause") +
        '</button><button type="button" class="btn btn-sm btn-danger" data-dl-action="cancel">Cancel</button></div></div>';
    }
    var shown = 0;
    var total = 0;
    for (var i = 0; i < unfinishedDownloads.length; i++) {
      var u = unfinishedDownloads[i];
      if (active && st.id && String(st.id) === String(u.id)) continue;
      shown++;
      total += u.size || 0;
      html +=
        '<div class="dl-row is-unfinished"><div class="dl-icon">' +
        DL_WARN_ICON +
        '</div><div class="dl-main"><div class="dl-name">' +
        escapeHtml(u.title || "Workshop item " + u.id) +
        '</div><div class="dl-meta">Unfinished download &middot; ' +
        escapeHtml(formatSize(u.size || 0)) +
        " downloaded so far &middot; ID " +
        escapeHtml(u.id) +
        '</div></div><div class="dl-actions">' +
        '<button type="button" class="btn btn-sm btn-primary" data-dl-action="retry" data-dl-id="' +
        escapeHtml(u.id) +
        '" data-dl-title="' +
        escapeHtml(u.title || "") +
        '"' +
        (u.busy ? " disabled" : "") +
        '>Resume</button><button type="button" class="btn btn-sm btn-danger" data-dl-action="discard" data-dl-id="' +
        escapeHtml(u.id) +
        '"' +
        (u.busy ? " disabled" : "") +
        ">Delete</button></div></div>";
    }
    libraryDownloadsEl.style.display = html ? "" : "none";
    libraryDownloadsList.innerHTML = html;
    if (libraryDownloadsSub) {
      var parts = [];
      if (active) parts.push("1 running");
      if (shown)
        parts.push(shown + " unfinished (" + formatSize(total) + " on disk)");
      libraryDownloadsSub.textContent = parts.join(" \u00b7 ");
    }
  }

  if (libraryDownloadsList) {
    libraryDownloadsList.onclick = function (e) {
      var t = e.target;
      while (
        t &&
        t !== libraryDownloadsList &&
        !t.getAttribute("data-dl-action")
      )
        t = t.parentNode;
      if (!t || t === libraryDownloadsList || t.disabled) return;
      var action = t.getAttribute("data-dl-action");
      var id = t.getAttribute("data-dl-id");
      var ex = getExternal();
      if (action === "pause" && ex.workshopPauseDownload) {
        ex.workshopPauseDownload();
      } else if (action === "resume" && ex.workshopResumeDownload) {
        ex.workshopResumeDownload();
      } else if (action === "cancel") {
        stopWorkshopDownloadCompletely();
        hideProgress();
        setTimeout(loadUnfinishedDownloads, 1500);
      } else if (action === "retry") {
        startWorkshopDownload(id, t.getAttribute("data-dl-title") || id);
      } else if (action === "discard") {
        showConfirm(
          "Delete partial files",
          "Delete the unfinished download for <strong>" +
            escapeHtml(id) +
            "</strong>? This frees the space it uses and cannot be undone.",
          function () {
            callBridgeAsync("workshopDiscardUnfinished", id, function (r) {
              if (String(r) !== "ok") showToast("Couldn't delete those files");
              loadUnfinishedDownloads();
            });
          },
          "Delete"
        );
        return;
      }
      setTimeout(renderLibraryDownloads, 150);
    };
  }

  setInterval(function () {
    if (activePage === "library") renderLibraryDownloads();
  }, 1000);

  function runningWorkshopName() {
    var st = readWorkshopStatus();
    var text = st && st.message ? st.message : "";
    text = text
      .replace(/^(Paused - |Downloading\s+)/, "")
      .replace(/\.\.\.$/, "");
    if (!text || /^(Initializing|Starting|Preparing)/.test(text))
      text = st && st.id ? "Workshop item " + st.id : "Another item";
    return text;
  }

  function startWorkshopDownload(id, displayName, update) {
    if (window._workshopPollInterval) {
      showConfirm(
        "Download in progress",
        "<strong>" +
          escapeHtml(runningWorkshopName()) +
          "</strong> is still downloading. Stop it and download <strong>" +
          escapeHtml(displayName || id) +
          "</strong> instead?",
        function () {
          stopWorkshopDownloadCompletely();
          setTimeout(function () {
            doStartWorkshopDownload(id, displayName, update);
          }, 300);
        },
        "Switch"
      );
      return;
    }
    doStartWorkshopDownload(id, displayName, update);
  }

  function pollWorkshopStatus() {
    try {
      var ex = getExternal();
      if (!ex || !ex.workshopGetStatus) return;
      var statusJson = ex.workshopGetStatus();
      if (!statusJson || statusJson.length === 0) return;
      var status =
        typeof statusJson === "string" ? JSON.parse(statusJson) : statusJson;
      if (status.downloadFolder)
        _workshopDownloadFolder = status.downloadFolder;
      if (!window._lastWorkshopTerminalState)
        window._lastWorkshopTerminalState = "";

      if (status.paused !== undefined) {
        var pauseBtn = document.getElementById("workshopProgressPause");
        var pauseFooter = document.getElementById("progressPause");
        if (status.paused && !window._workshopIsPaused) {
          window._workshopIsPaused = true;
          if (pauseBtn) {
            pauseBtn.innerHTML = RESUME_ICON;
            pauseBtn.title = "Resume";
          }
          if (pauseFooter) {
            pauseFooter.innerHTML = RESUME_ICON;
            pauseFooter.title = "Resume";
          }
        } else if (!status.paused && window._workshopIsPaused) {
          window._workshopIsPaused = false;
          if (pauseBtn) {
            pauseBtn.innerHTML = PAUSE_ICON;
            pauseBtn.title = "Pause";
          }
          if (pauseFooter) {
            pauseFooter.innerHTML = PAUSE_ICON;
            pauseFooter.title = "Pause";
          }
        }
      }

      var msgEl = document.getElementById("workshopStatusMessage");
      var detEl = document.getElementById("workshopStatusDetails");
      var pctEl = document.getElementById("workshopProgressPercent");

      if (status.message && status.message.length > 0) {
        if (msgEl) msgEl.textContent = status.message;
        if (detEl) detEl.textContent = status.details || "";

        if (status.progress !== undefined && status.progress > 0) {
          if (window._wsIndeterminate) {
            window._wsIndeterminate = false;
            workshopProgressFill.classList.remove("indeterminate");
            workshopProgressFill.style.transform = "";
            var pf2 = document.getElementById("progressFill");
            if (pf2) {
              pf2.classList.remove("indeterminate");
              pf2.style.transform = "";
            }
          }
          var p = Math.min(status.progress, 99);
          workshopProgressFill.style.width = p + "%";
          if (pctEl) pctEl.textContent = p.toFixed(1) + "%";
          showProgress(status.message, p, status.details);
        } else {
          if (!window._wsIndeterminate) {
            window._wsIndeterminate = true;
            workshopProgressFill.classList.add("indeterminate");
            var pf3 = document.getElementById("progressFill");
            if (pf3) pf3.classList.add("indeterminate");
          }
          if (pctEl) pctEl.textContent = "";
          showProgress(status.message, -1, status.details);
        }

        var isDone = status.message.indexOf("Done") !== -1;
        var isError = status.message.indexOf("Error") !== -1;
        var isCanceled = status.message.indexOf("Canceled") !== -1;
        var isAlready = status.message.indexOf("Already installed") !== -1;

        if (isDone || isError || isCanceled || isAlready) {
          setProgressState(isDone ? "done" : isError ? "error" : "");
          if (window._workshopPollInterval) {
            clearInterval(window._workshopPollInterval);
            window._workshopPollInterval = null;
          }
          workshopDownloadBtn.disabled = false;
          setTimeout(refreshModsGrid, 500);
          if (window._lastWorkshopTerminalState !== status.message) {
            window._lastWorkshopTerminalState = status.message;
            if (isDone) {
              if (msgEl) msgEl.style.color = "rgba(34,197,94,0.9)";
              showToast(
                status.details || "Workshop item installed successfully."
              );
            } else if (isCanceled) {
              if (msgEl) msgEl.style.color = "rgba(250,204,21,0.9)";
            } else if (isAlready) {
              if (msgEl) msgEl.style.color = "rgba(249,115,22,0.9)";
              showMessage(
                "Already Installed",
                status.details ||
                  "This item is already installed. Remove it first to reinstall."
              );
            } else {
              if (msgEl) msgEl.style.color = "rgba(239,68,68,0.9)";
              showMessage(
                "Workshop Error",
                status.message + (status.details ? "\n" + status.details : "")
              );
            }
          }
          if (isCanceled) {
            workshopProgress.style.display = "none";
            if (msgEl) msgEl.style.color = "rgba(249,115,22,0.9)";
            hideProgress();
          } else if (isAlready) {
            workshopProgress.style.display = "none";
            if (msgEl) msgEl.style.color = "rgba(249,115,22,0.9)";
            hideProgress();
          } else if (isDone) {
            if (workshopId) workshopId.value = "";
            setTimeout(function () {
              workshopProgress.style.display = "none";
              if (msgEl) msgEl.style.color = "rgba(249,115,22,0.9)";
            }, 4000);
            scheduleProgressHide(4000);
          } else if (isError) {
            setTimeout(function () {
              workshopProgress.style.display = "none";
              if (msgEl) msgEl.style.color = "rgba(249,115,22,0.9)";
            }, 5000);
            scheduleProgressHide(5000);
          }
        }
      }
    } catch (e) {}
  }

  workshopDownloadBtn.onclick = function () {
    var id = ((workshopId && workshopId.value) || "").replace(/^\s+|\s+$/g, "");
    if (!id) {
      if (workshopStatus)
        workshopStatus.textContent = "Enter a Workshop ID or link.";
      return;
    }
    startWorkshopDownload(id, id);
  };

  var workshopProgressCancel = document.getElementById(
    "workshopProgressCancel"
  );
  if (workshopProgressCancel)
    workshopProgressCancel.onclick = function () {
      stopWorkshopDownloadCompletely();
    };

  var workshopProgressPause = document.getElementById("workshopProgressPause");
  window._workshopIsPaused = false;
  if (workshopProgressPause) {
    workshopProgressPause.onclick = function () {
      try {
        var ex = getExternal();
        if (!ex) return;
        if (window._workshopIsPaused) {
          if (ex.workshopResumeDownload) ex.workshopResumeDownload();
          window._workshopIsPaused = false;
          workshopProgressPause.innerHTML = PAUSE_ICON;
          workshopProgressPause.title = "Pause";
          var pf = document.getElementById("progressPause");
          if (pf) {
            pf.innerHTML = PAUSE_ICON;
            pf.title = "Pause";
          }
        } else {
          if (ex.workshopPauseDownload) ex.workshopPauseDownload();
          window._workshopIsPaused = true;
          workshopProgressPause.innerHTML = RESUME_ICON;
          workshopProgressPause.title = "Resume";
          var pf2 = document.getElementById("progressPause");
          if (pf2) {
            pf2.innerHTML = RESUME_ICON;
            pf2.title = "Resume";
          }
        }
      } catch (e) {}
    };
  }

  var progressPauseBtn = document.getElementById("progressPause");
  if (progressPauseBtn) {
    progressPauseBtn.onclick = function () {
      if (workshopProgressPause) workshopProgressPause.click();
    };
  }

  document.getElementById("progressCancel").onclick = function () {
    stopWorkshopDownloadCompletely();
  };

  progressOpenFolder.onclick = function () {
    if (_workshopDownloadFolder && _workshopDownloadFolder.length > 0) {
      try {
        getExternal().openUrl(_workshopDownloadFolder);
      } catch (e) {}
    }
  };

  var _modsListPollInterval = null;
  var _removeProgressPollInterval = null;

  var libraryFilter = "all";
  var librarySort = "default";
  try {
    librarySort = localStorage.getItem("librarySort") || "default";
  } catch (e) {}
  var librarySortSelect = document.getElementById("librarySortSelect");
  var libraryFilters = document.getElementById("libraryFilters");
  var libraryUpdateBadge = document.getElementById("libraryUpdateBadge");

  function libraryItemKind(item) {
    var type = String((item && item.type) || "").toLowerCase();
    return type.indexOf("map") !== -1 ? "map" : "mod";
  }

  function libraryItemSize(item) {
    return parseInt(item.localSize, 10) || parseInt(item.file_size, 10) || 0;
  }

  function getFilteredModsItems() {
    var items = modsItemsCache || [];
    var query = librarySearchInput
      ? (librarySearchInput.value || "").replace(/^\s+|\s+$/g, "").toLowerCase()
      : "";
    var filtered = [];
    for (var i = 0; i < items.length; i++) {
      var item = items[i] || {};
      if (libraryFilter === "update" && !item.needsUpdate) continue;
      if (
        (libraryFilter === "map" || libraryFilter === "mod") &&
        libraryItemKind(item) !== libraryFilter
      )
        continue;
      if (query) {
        var searchable = [
          item.name,
          item.folder,
          item.type,
          item.description,
          item.id,
          item.source,
        ]
          .join(" ")
          .toLowerCase();
        if (searchable.indexOf(query) === -1) continue;
      }
      filtered.push(item);
    }
    if (librarySort === "name") {
      filtered.sort(function (a, b) {
        var na = String(a.name || a.folder || "").toLowerCase();
        var nb = String(b.name || b.folder || "").toLowerCase();
        return na < nb ? -1 : na > nb ? 1 : 0;
      });
    } else if (librarySort === "size") {
      filtered.sort(function (a, b) {
        return libraryItemSize(b) - libraryItemSize(a);
      });
    } else if (librarySort === "updates") {
      filtered.sort(function (a, b) {
        return (b.needsUpdate ? 1 : 0) - (a.needsUpdate ? 1 : 0);
      });
    }
    return filtered;
  }

  function setChipCount(id, count) {
    var el = document.getElementById(id);
    if (el) el.textContent = count > 0 ? String(count) : "";
  }

  function updateLibraryCount(visibleCount) {
    var items = modsItemsCache || [];
    var maps = 0;
    var updates = 0;
    for (var i = 0; i < items.length; i++) {
      if (libraryItemKind(items[i]) === "map") maps++;
      if (items[i].needsUpdate) updates++;
    }
    if (libraryItemCount) libraryItemCount.textContent = String(items.length);
    setChipCount("libraryMapCount", maps);
    setChipCount("libraryModCount", items.length - maps);
    setChipCount("libraryUpdateCount", updates);
    var updateAllBtn = document.getElementById("libraryUpdateAllBtn");
    if (updateAllBtn) {
      updateAllBtn.style.display = updates > 0 ? "" : "none";
      updateAllBtn.textContent = "Update all (" + updates + ")";
    }
    if (libraryUpdateBadge) {
      libraryUpdateBadge.textContent = updates > 99 ? "99+" : String(updates);
      libraryUpdateBadge.className =
        "nav-badge" + (updates > 0 ? " visible" : "");
      libraryUpdateBadge.title =
        updates + " update" + (updates === 1 ? "" : "s") + " available";
    }
  }

  function setLibraryRefreshing(refreshing) {
    modsRefreshInFlight = refreshing;
    if (!workshopRefreshBtn) return;
    workshopRefreshBtn.disabled = refreshing;
    workshopRefreshBtn.title = refreshing ? "Refreshing..." : "Refresh";
  }

  var LIST_ICON =
    '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M9 6h11M9 12h11M9 18h11" /><path d="M4.5 6h.01M4.5 12h.01M4.5 18h.01" /></svg>';
  var GRID_ICON =
    '<svg viewBox="0 0 24 24" aria-hidden="true"><rect x="4" y="4" width="6.5" height="6.5" rx="1.4" /><rect x="13.5" y="4" width="6.5" height="6.5" rx="1.4" /><rect x="4" y="13.5" width="6.5" height="6.5" rx="1.4" /><rect x="13.5" y="13.5" width="6.5" height="6.5" rx="1.4" /></svg>';

  function applyLibraryViewMode() {
    var listMode = libraryViewMode === "list";
    modsPageSize = listMode ? 20 : 12;
    if (modsGrid) {
      if (listMode) modsGrid.classList.add("list-view");
      else modsGrid.classList.remove("list-view");
    }
    if (libraryViewToggleBtn) {
      libraryViewToggleBtn.innerHTML = listMode ? GRID_ICON : LIST_ICON;
      libraryViewToggleBtn.title = listMode ? "Grid view" : "List view";
      libraryViewToggleBtn.setAttribute(
        "aria-pressed",
        listMode ? "true" : "false"
      );
    }
  }

  function applyLibraryFilterUI() {
    if (!libraryFilters) return;
    var chips = libraryFilters.querySelectorAll(".chip");
    for (var i = 0; i < chips.length; i++) {
      if (chips[i].getAttribute("data-filter") === libraryFilter)
        chips[i].classList.add("active");
      else chips[i].classList.remove("active");
    }
  }

  if (libraryFilters) {
    libraryFilters.onclick = function (e) {
      var t = e.target;
      while (t && t !== libraryFilters && !t.getAttribute("data-filter"))
        t = t.parentNode;
      if (!t || t === libraryFilters) return;
      libraryFilter = t.getAttribute("data-filter") || "all";
      modsPage = 1;
      applyLibraryFilterUI();
      renderModsPage();
    };
  }

  if (librarySortSelect) {
    librarySortSelect.value = librarySort;
    if (librarySortSelect.value !== librarySort) {
      librarySort = "default";
      librarySortSelect.value = "default";
    }
    librarySortSelect.onchange = function () {
      librarySort = librarySortSelect.value || "default";
      try {
        localStorage.setItem("librarySort", librarySort);
      } catch (e) {}
      modsPage = 1;
      renderModsPage();
    };
  }

  window.showLibraryUpdates = function () {
    libraryFilter = "update";
    modsPage = 1;
    applyLibraryFilterUI();
    setPage("library");
    renderModsPage();
  };

  function removeLibraryItemFromCache(folderName, itemPath) {
    var folder = String(folderName || "").toLowerCase();
    var path = String(itemPath || "").toLowerCase();
    var remaining = [];
    for (var i = 0; i < modsItemsCache.length; i++) {
      var item = modsItemsCache[i] || {};
      var samePath = path && String(item.path || "").toLowerCase() === path;
      var sameFolder =
        folder && String(item.folder || "").toLowerCase() === folder;
      if (!samePath && !sameFolder) remaining.push(item);
    }
    modsItemsCache = remaining;
    renderModsPage();
  }

  if (librarySearchInput) {
    librarySearchInput.oninput = function () {
      modsPage = 1;
      renderModsPage();
    };
  }

  if (librarySearchClearBtn) {
    librarySearchClearBtn.onclick = function () {
      if (librarySearchInput) {
        librarySearchInput.value = "";
        librarySearchInput.focus();
      }
      modsPage = 1;
      renderModsPage();
    };
  }

  if (libraryViewToggleBtn) {
    libraryViewToggleBtn.onclick = function () {
      libraryViewMode = libraryViewMode === "list" ? "grid" : "list";
      try {
        localStorage.setItem("libraryViewMode", libraryViewMode);
      } catch (e) {}
      modsPage = 1;
      applyLibraryViewMode();
      renderModsPage();
    };
  }

  applyLibraryViewMode();

  function startRemoveProgressPoll() {
    var bar = document.getElementById("removeProgressBar");
    var msg = document.getElementById("removeMsg");
    var det = document.getElementById("removeDetails");
    var fill = document.getElementById("removeFill");
    if (!bar) return;
    bar.style.display = "block";
    if (msg) msg.textContent = "Removing...";
    if (det) det.textContent = "";
    if (fill) {
      fill.style.width = "0%";
      fill.classList.add("indeterminate");
    }
    if (_removeProgressPollInterval) clearInterval(_removeProgressPollInterval);
    var pollCount = 0;
    var removalFailure = "";
    _removeProgressPollInterval = setInterval(function () {
      pollCount++;
      if (pollCount > 600) {
        clearInterval(_removeProgressPollInterval);
        _removeProgressPollInterval = null;
        bar.style.display = "none";
        refreshModsGrid();
        return;
      }
      try {
        var ex = getExternal();
        if (!ex || !ex.getRemoveStatus) return;
        var sj = ex.getRemoveStatus();
        if (!sj) return;
        var st = typeof sj === "string" ? JSON.parse(sj) : sj;
        if (
          st.message &&
          (st.message.toLowerCase().indexOf("failed") !== -1 ||
            st.message.toLowerCase().indexOf("error") !== -1)
        )
          removalFailure = st.details || st.message;
        if (msg) msg.textContent = st.message || "Removing...";
        if (det) det.textContent = st.details || "";
        if (fill) {
          if (st.progress >= 0 && st.progress <= 100) {
            fill.classList.remove("indeterminate");
            fill.style.transform = "";
            fill.style.width = Math.min(st.progress, 100) + "%";
          } else {
            fill.classList.add("indeterminate");
            fill.style.width = "";
          }
        }
        if (!st.running) {
          clearInterval(_removeProgressPollInterval);
          _removeProgressPollInterval = null;
          setTimeout(function () {
            bar.style.display = "none";
            if (fill) {
              fill.classList.remove("indeterminate");
              fill.style.width = "0%";
              fill.style.transform = "";
            }
            refreshModsGrid();
            if (removalFailure) showMessage("Removal failed", removalFailure);
          }, 150);
        }
      } catch (e) {}
    }, 200);
  }

  function readLibraryList(ex) {
    var list = ex.workshopList();
    return list ? (typeof list === "string" ? JSON.parse(list) : list) : [];
  }

  function showLibraryState(icon, text) {
    modsGrid.innerHTML =
      '<div class="empty-state">' +
      icon +
      '<div class="empty-state-text">' +
      text +
      "</div></div>";
    if (modsPagination) modsPagination.style.display = "none";
  }

  function finishModsRefresh(items) {
    modsItemsCache = items;
    modsInitialized = true;
    renderModsPage();
    setLibraryRefreshing(false);
    if (modsRefreshQueued) {
      modsRefreshQueued = false;
      refreshModsGrid();
    }
  }

  function refreshModsGrid() {
    if (modsRefreshInFlight) {
      modsRefreshQueued = true;
      return;
    }
    var ex = getExternal();
    if (!ex || !ex.workshopListAsync) {
      modsInitialized = true;
      renderModsPage();
      return;
    }
    try {
      if (!modsInitialized) {
        var cached = readLibraryList(ex);
        if (cached.length) {
          finishModsRefresh(cached);
        } else {
          updateLibraryCount(0);
          showLibraryState(
            '<div class="loading-spinner"></div>',
            "Scanning installed items..."
          );
        }
      }
      setLibraryRefreshing(true);
      ex.workshopListAsync();
      if (_modsListPollInterval) clearInterval(_modsListPollInterval);
      var polls = 0;
      _modsListPollInterval = setInterval(function () {
        try {
          if (ex.workshopListIsLoading() === "true" && ++polls < 300) return;
          clearInterval(_modsListPollInterval);
          _modsListPollInterval = null;
          finishModsRefresh(readLibraryList(ex));
        } catch (e) {
          clearInterval(_modsListPollInterval);
          _modsListPollInterval = null;
          setLibraryRefreshing(false);
          if (!modsItemsCache.length)
            showLibraryState(
              '<div class="empty-state-icon">&#9888;</div>',
              "Error loading workshop items"
            );
        }
      }, 100);
    } catch (e) {
      setLibraryRefreshing(false);
      if (!modsItemsCache.length)
        showLibraryState(
          '<div class="empty-state-icon">&#9888;</div>',
          "Error loading workshop items"
        );
    }
  }

  var STEAM_ICON =
    '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M14 4h6v6" /><path d="M20 4l-9 9" /><path d="M18 14v4.5a1.5 1.5 0 0 1-1.5 1.5h-11A1.5 1.5 0 0 1 4 18.5v-11A1.5 1.5 0 0 1 5.5 6H10" /></svg>';
  var TRASH_ICON =
    '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 7h16M9.5 7V4.5h5V7M6 7l.9 12.1a1.5 1.5 0 0 0 1.5 1.4h7.2a1.5 1.5 0 0 0 1.5-1.4L18 7" /></svg>';

  function itemInitials(name) {
    var words = String(name || "?")
      .replace(/[^A-Za-z0-9 ]+/g, " ")
      .replace(/^\s+|\s+$/g, "")
      .split(/\s+/);
    var out = "";
    for (var i = 0; i < words.length && out.length < 2; i++) {
      if (words[i]) out += words[i].charAt(0).toUpperCase();
    }
    return out || "?";
  }

  function confirmRemoveLibraryItem(folderName, itemName, itemPath) {
    if (!folderName && !itemPath) {
      showMessage("Remove", "Cannot remove: folder name is missing.");
      return;
    }
    var rb =
      "Remove <strong>" +
      (itemName || folderName).replace(/</g, "&lt;") +
      "</strong> from your game folder?";
    showConfirm("Remove workshop item", rb, function () {
      var ex = getExternal();
      if (!ex) {
        showMessage("Remove", "Workshop remove is not available.");
        return;
      }
      var done = false;
      var removeResult = "";
      if (itemPath) {
        try {
          removeResult = ex.workshopRemoveByPath(itemPath);
          done = removeResult === "started";
        } catch (e1) {}
        if (!done)
          try {
            removeResult = ex.invoke("workshopRemoveByPath", itemPath);
            done = removeResult === "started";
          } catch (e2) {}
      } else {
        try {
          removeResult = ex.workshopRemove(folderName);
          done = removeResult === "started";
        } catch (e1) {}
        if (!done)
          try {
            removeResult = ex.invoke("workshopRemove", folderName);
            done = removeResult === "started";
          } catch (e2) {}
      }
      if (done) {
        removeLibraryItemFromCache(folderName, itemPath);
        startRemoveProgressPoll();
      } else if (removeResult === "already_running") {
        showMessage("Remove", "Another removal is already running.");
      } else {
        showMessage("Remove", "Workshop remove is not available.");
      }
    });
  }

  function buildModCard(item) {
    var displayName = item.name || item.folder || "Unknown";
    var card = document.createElement("div");
    card.className = "mod-card" + (item.needsUpdate ? " has-update" : "");

    var imgWrap = document.createElement("div");
    imgWrap.className = "mod-card-image-wrap";
    var placeholder = document.createElement("div");
    placeholder.className = "mod-card-noimg";
    placeholder.textContent = itemInitials(displayName);
    imgWrap.appendChild(placeholder);
    if (item.image && String(item.image).length > 0) {
      var img = document.createElement("img");
      img.alt = "";
      img.loading = "lazy";
      img.decoding = "async";
      img.onerror = function () {
        if (this.parentNode) this.parentNode.removeChild(this);
      };
      img.src = item.image;
      imgWrap.appendChild(img);
    }
    var typeBadge = document.createElement("span");
    typeBadge.className = "mod-card-type";
    typeBadge.textContent =
      (item.type || "mod") + (item.source === "steam" ? " · Steam" : "");
    imgWrap.appendChild(typeBadge);
    if (item.needsUpdate) {
      var flag = document.createElement("span");
      flag.className = "mod-card-flag";
      flag.textContent = "Update";
      imgWrap.appendChild(flag);
    }
    card.appendChild(imgWrap);

    var body = document.createElement("div");
    body.className = "mod-card-body";

    var header = document.createElement("div");
    header.className = "mod-card-header";
    var nameDiv = document.createElement("div");
    nameDiv.className = "mod-card-name";
    nameDiv.textContent = displayName;
    nameDiv.title = displayName;
    header.appendChild(nameDiv);

    var descText = item.description || "";
    if (descText.length > 0) {
      var descDiv = document.createElement("div");
      descDiv.className = "mod-card-description";
      descDiv.textContent = stripBBCode(descText.replace(/[\r\n]+/g, " "));
      header.appendChild(descDiv);
    }

    var metaDiv = document.createElement("div");
    metaDiv.className = "mod-card-meta";
    var sz = libraryItemSize(item);
    if (sz > 0) {
      var sizeSpan = document.createElement("span");
      sizeSpan.textContent = formatSize(sz);
      metaDiv.appendChild(sizeSpan);
    }
    var folderSpan = document.createElement("span");
    folderSpan.textContent = item.folder || "";
    if (item.folder) metaDiv.appendChild(folderSpan);
    header.appendChild(metaDiv);
    body.appendChild(header);

    var actions = document.createElement("div");
    actions.className = "mod-card-actions";
    if (item.id && String(item.id).length > 0) {
      if (item.needsUpdate) {
        var updateBtn = document.createElement("button");
        updateBtn.type = "button";
        updateBtn.className = "btn is-update";
        updateBtn.textContent = "Update now";
        (function (itemId, itemName) {
          updateBtn.onclick = function (e) {
            e.stopPropagation();
            startWorkshopDownload(itemId, itemName, true);
          };
        })(item.id, displayName);
        actions.appendChild(updateBtn);
      }

      var viewBtn = document.createElement("button");
      viewBtn.type = "button";
      viewBtn.className = "btn btn-icon";
      viewBtn.title = "View on Steam Workshop";
      viewBtn.innerHTML = STEAM_ICON;
      viewBtn.setAttribute(
        "data-open-url",
        "https://steamcommunity.com/sharedfiles/filedetails/?id=" +
          String(item.id)
      );
      actions.appendChild(viewBtn);
    }

    var removeBtn = document.createElement("button");
    removeBtn.type = "button";
    removeBtn.className = "btn btn-icon btn-remove";
    removeBtn.title = "Remove";
    removeBtn.innerHTML = TRASH_ICON;
    (function (folderName, itemName, itemPath) {
      removeBtn.onclick = function (e) {
        e.stopPropagation();
        confirmRemoveLibraryItem(folderName, itemName, itemPath);
      };
    })(item.folder || "", displayName, item.path || "");
    actions.appendChild(removeBtn);
    body.appendChild(actions);
    card.appendChild(body);

    card.onclick = function (e) {
      var t = e.target;
      while (t && t !== card) {
        if (
          t.className &&
          String(t.className).indexOf("mod-card-actions") !== -1
        )
          return;
        t = t.parentNode;
      }
      showLibraryModModal(item);
    };
    return card;
  }

  function renderModsPage() {
    modsGrid.innerHTML = "";
    var visibleItems = getFilteredModsItems();
    updateLibraryCount(visibleItems.length);
    if (!modsItemsCache || modsItemsCache.length === 0) {
      modsGrid.innerHTML =
        '<div class="empty-state"><div class="empty-state-icon">&#128230;</div><div class="empty-state-text">No workshop items installed yet</div></div>';
      if (modsPagination) modsPagination.style.display = "none";
      return;
    }
    if (visibleItems.length === 0) {
      modsGrid.innerHTML =
        '<div class="empty-state"><div class="empty-state-icon">&#128269;</div><div class="empty-state-text">' +
        (libraryFilter === "update" &&
        !(librarySearchInput && librarySearchInput.value)
          ? "Everything is up to date"
          : "No installed items match your filters") +
        "</div></div>";
      if (modsPagination) modsPagination.style.display = "none";
      return;
    }
    var totalPages = Math.ceil(visibleItems.length / modsPageSize) || 1;
    if (modsPage < 1) modsPage = 1;
    if (modsPage > totalPages) modsPage = totalPages;
    var start = (modsPage - 1) * modsPageSize;
    var end = Math.min(start + modsPageSize, visibleItems.length);
    var fragment = document.createDocumentFragment();
    for (var i = start; i < end; i++) {
      fragment.appendChild(buildModCard(visibleItems[i]));
    }
    modsGrid.appendChild(fragment);

    if (modsPagination) {
      if (totalPages > 1) {
        modsPagination.style.display = "flex";
        if (modsPageLabel)
          modsPageLabel.textContent = "Page " + modsPage + " / " + totalPages;
        if (modsPrevPageBtn) modsPrevPageBtn.disabled = modsPage <= 1;
        if (modsNextPageBtn) modsNextPageBtn.disabled = modsPage >= totalPages;
      } else {
        modsPagination.style.display = "none";
      }
    }
  }

  modsGrid.onclick = function (e) {
    var t = e.target;
    while (t && t !== modsGrid) {
      var url = t.getAttribute && t.getAttribute("data-open-url");
      if (url) {
        e.preventDefault();
        e.stopPropagation();
        try {
          getExternal().openUrl(url);
        } catch (err) {}
        return;
      }
      t = t.parentNode;
    }
  };

  if (modsPrevPageBtn) {
    modsPrevPageBtn.onclick = function () {
      if (modsPage > 1) {
        modsPage--;
        renderModsPage();
      }
    };
  }

  if (modsNextPageBtn) {
    modsNextPageBtn.onclick = function () {
      var tp = Math.ceil(getFilteredModsItems().length / modsPageSize) || 1;
      if (modsPage < tp) {
        modsPage++;
        renderModsPage();
      }
    };
  }

  if (workshopRefreshBtn)
    workshopRefreshBtn.onclick = function () {
      refreshModsGrid();
    };

  document.getElementById("deleteAllModsBtn").onclick = function () {
    var items = modsItemsCache || [];
    var lh =
      '<p style="margin:0 0 8px 0;">Remove <strong>' +
      items.length +
      "</strong> workshop item" +
      (items.length !== 1 ? "s" : "") +
      " from your game folder? This cannot be undone.</p>";
    if (items.length > 0) {
      lh += '<ul class="confirm-item-list">';
      for (var ci = 0; ci < items.length; ci++) {
        var cItem = items[ci];
        var cName = (cItem.name || cItem.folder || "Unknown").replace(
          /</g,
          "&lt;"
        );
        var cSz2 =
          parseInt(cItem.localSize, 10) || parseInt(cItem.file_size, 10) || 0;
        var cSzStr = cSz2 > 0 ? formatSize(cSz2) : "";
        lh +=
          '<li><span class="item-name">' +
          cName +
          "</span>" +
          (cSzStr ? '<span class="item-size">' + cSzStr + "</span>" : "") +
          "</li>";
      }
      lh += "</ul>";
    }
    showConfirm("Delete all mods", lh, function () {
      var ex = getExternal();
      if (!ex) return;
      var done = false;
      var removeResult = "";
      try {
        removeResult = ex.workshopRemoveAll();
        done = removeResult === "started";
      } catch (e1) {}
      if (!done)
        try {
          removeResult = ex.invoke("workshopRemoveAll", "");
          done = removeResult === "started";
        } catch (e2) {}
      if (done) {
        modsItemsCache = [];
        modsPage = 1;
        renderModsPage();
        startRemoveProgressPoll();
      } else if (removeResult === "already_running") {
        showMessage("Delete all mods", "Another removal is already running.");
      }
    });
  };

  function libraryItemsNeedingUpdate(items) {
    var out = [];
    for (var i = 0; i < (items || []).length; i++) {
      if (items[i].needsUpdate && items[i].id && String(items[i].id).length > 0)
        out.push(items[i]);
    }
    return out;
  }

  var libraryUpdatesRunning = false;

  function setLibraryUpdateButtons(disabled) {
    var check = document.getElementById("checkUpdatesBtn");
    var all = document.getElementById("libraryUpdateAllBtn");
    if (check) check.disabled = disabled;
    if (all) all.disabled = disabled;
  }

  function runLibraryUpdates(toUpdate) {
    var ex2 = getExternal();
    if (!ex2 || libraryUpdatesRunning) return;
    libraryUpdatesRunning = true;
    setLibraryUpdateButtons(true);
    workshopDownloadBtn.disabled = true;
    window._workshopCanceled = false;
    var idx = 0;
    function updateNext() {
      if (idx >= toUpdate.length || window._workshopCanceled) {
        libraryUpdatesRunning = false;
        workshopDownloadBtn.disabled = false;
        setLibraryUpdateButtons(false);
        setTimeout(refreshModsGrid, 500);
        return;
      }
      var it = toUpdate[idx];
      try {
        if (ex2.workshopUpdate) ex2.workshopUpdate(String(it.id));
        else ex2.workshopDownload(String(it.id));
      } catch (e) {}
      var upi = setInterval(function () {
        if (window._workshopCanceled) {
          clearInterval(upi);
          updateNext();
          return;
        }
        pollWorkshopStatus();
        var ex3 = getExternal();
        if (ex3 && ex3.workshopGetStatus) {
          var sj = ex3.workshopGetStatus();
          if (sj) {
            var st = typeof sj === "string" ? JSON.parse(sj) : sj;
            if (
              st.message &&
              (st.message.indexOf("Done") !== -1 ||
                st.message.indexOf("Error") !== -1 ||
                st.message.indexOf("Already installed") !== -1)
            ) {
              clearInterval(upi);
              idx++;
              setTimeout(updateNext, 300);
            }
          }
        }
      }, 500);
    }
    updateNext();
  }

  document.getElementById("libraryUpdateAllBtn").onclick = function () {
    var toUpdate = libraryItemsNeedingUpdate(modsItemsCache);
    if (toUpdate.length === 0) {
      showToast("All items are up to date");
      return;
    }
    runLibraryUpdates(toUpdate);
  };

  document.getElementById("checkUpdatesBtn").onclick = function () {
    var wsStatus = document.getElementById("workshopStatus");
    try {
      var ex = getExternal();
      if (!ex || !ex.workshopList) {
        if (wsStatus) wsStatus.textContent = "Cannot check updates.";
        return;
      }
      document.getElementById("checkUpdatesBtn").disabled = true;
      if (ex.workshopListAsync) ex.workshopListAsync();
      var cpCount = 0;
      var checkPoll = setInterval(function () {
        cpCount++;
        if (cpCount > 300) {
          clearInterval(checkPoll);
          document.getElementById("checkUpdatesBtn").disabled = false;
          return;
        }
        try {
          var ex2 = getExternal();
          if (!ex2) return;
          var isLoading =
            ex2.workshopListIsLoading && ex2.workshopListIsLoading() === "true";
          if (!isLoading) {
            clearInterval(checkPoll);
            var list = ex2.workshopList();
            if (!list || list.length === 0) {
              document.getElementById("checkUpdatesBtn").disabled = false;
              return;
            }
            var items2 = typeof list === "string" ? JSON.parse(list) : list;
            modsItemsCache = items2;
            modsPage = 1;
            renderModsPage();
            var toUpdate = libraryItemsNeedingUpdate(items2);
            if (toUpdate.length === 0) {
              document.getElementById("checkUpdatesBtn").disabled = false;
              showToast("All items are up to date");
              return;
            }
            runLibraryUpdates(toUpdate);
          }
        } catch (e) {
          document.getElementById("checkUpdatesBtn").disabled = false;
        }
      }, 100);
    } catch (e) {
      document.getElementById("checkUpdatesBtn").disabled = false;
    }
  };

  document.getElementById("manageInstallBtn").onclick = function () {
    if (manageInstallPopup) manageInstallPopup.classList.add("active");
    loadComponents();
  };

  function hideManagePopup() {
    if (manageInstallPopup) manageInstallPopup.classList.remove("active");
  }
  manageInstallPopup.querySelector(".popup-close").onclick = hideManagePopup;
  document.getElementById("popupCancel").onclick = hideManagePopup;
  manageInstallPopup.onclick = function (e) {
    if (e.target === manageInstallPopup) hideManagePopup();
  };

  var componentSelection = {
    campaign: false,
    multiplayer: false,
    zombies: false,
  };
  var modeFilesInfo = {};

  function loadComponents() {
    var list = document.getElementById("componentsList");
    list.innerHTML =
      '<div class="workshop-loading" style="min-height:120px;padding:16px"><div class="loading-spinner"></div><span>Scanning files...</span></div>';
    componentSelection = {
      campaign: false,
      multiplayer: false,
      zombies: false,
    };
    var token = ++loadComponentsToken;
    callBridgeAsync("getModeFilesInfo", null, function (raw) {
      if (token !== loadComponentsToken) return;
      try {
        modeFilesInfo = (typeof raw === "string" ? JSON.parse(raw) : raw) || {};
      } catch (e) {
        modeFilesInfo = {};
      }
      renderComponents(list);
    });
  }

  var loadComponentsToken = 0;

  function renderComponents(list) {
    var items = [
      { id: "campaign", name: "Campaign", prefix: "cp_" },
      { id: "multiplayer", name: "Multiplayer", prefix: "mp_" },
      { id: "zombies", name: "Zombies", prefix: "zm_" },
    ];
    list.innerHTML = "";
    for (var i = 0; i < items.length; i++) {
      var it = items[i];
      var info = modeFilesInfo[it.id] || {
        count: 0,
        size: 0,
        sizeHuman: "0 B",
      };
      var installed = info.count > 0;
      var sizeText = installed
        ? info.sizeHuman + " (" + info.count + " files)"
        : "Not installed";
      var div = document.createElement("div");
      div.className = "component-item";
      if (!installed) div.style.opacity = "0.5";
      div.innerHTML =
        '<div class="component-checkbox">' +
        '<input type="checkbox" id="comp-' +
        it.id +
        '" data-comp="' +
        it.id +
        '"' +
        (installed ? "" : " disabled") +
        ">" +
        '<span class="checkbox-visual"></span></div>' +
        '<div class="component-info"><div class="component-name">' +
        it.name +
        "</div>" +
        '<span class="component-size">' +
        sizeText +
        "</span></div>";
      list.appendChild(div);
      if (installed) {
        var cb = div.querySelector('input[type="checkbox"]');
        cb.onchange = function () {
          componentSelection[this.getAttribute("data-comp")] = this.checked;
        };
        div.onclick = function (e) {
          if (e.target.type !== "checkbox") {
            var inp = this.querySelector('input[type="checkbox"]');
            if (inp && !inp.disabled) {
              inp.checked = !inp.checked;
              componentSelection[inp.getAttribute("data-comp")] = inp.checked;
            }
          }
        };
      }
    }
  }

  document.getElementById("popupApply").onclick = function () {
    var selected = [];
    var names = [];
    var prefixMap = { campaign: "cp_", multiplayer: "mp_", zombies: "zm_" };
    var nameMap = {
      campaign: "Campaign",
      multiplayer: "Multiplayer",
      zombies: "Zombies",
    };
    for (var key in componentSelection) {
      if (
        componentSelection[key] &&
        modeFilesInfo[key] &&
        modeFilesInfo[key].count > 0
      ) {
        selected.push(prefixMap[key]);
        names.push(nameMap[key] + " (" + modeFilesInfo[key].sizeHuman + ")");
      }
    }
    if (selected.length === 0) {
      showMessage(
        "Delete",
        "No game modes selected or selected modes have no files."
      );
      return;
    }
    hideManagePopup();
    showConfirm(
      "Delete Game Modes",
      "Are you sure you want to remove " +
        names.join(", ") +
        "? This cannot be undone.",
      function () {
        try {
          var ex = getExternal();
          if (ex && ex.removeModeFiles) {
            var result = ex.removeModeFiles(selected.join(","));
            var r = typeof result === "string" ? JSON.parse(result) : result;
            var msg =
              "Removed " + r.removedCount + " files (" + r.removedSize + ")";
            if (r.failedCount > 0)
              msg += "\nFailed to remove " + r.failedCount + " files";
            showMessage("Delete Complete", msg);
          }
        } catch (e) {
          showMessage("Error", "Failed to remove files: " + e.message);
        }
      }
    );
  };

  (function () {
    var verifyPopup = document.getElementById("verifyPopup");
    var verifyStartBtn = document.getElementById("verifyStartBtn");
    var verifyCancelBtn = document.getElementById("verifyCancelBtn");
    var verifyProgressSection = document.getElementById(
      "verifyProgressSection"
    );
    var verifyStatusMsg = document.getElementById("verifyStatusMsg");
    var verifyProgressFill2 = document.getElementById("verifyProgressFill");
    var verifyProgressPct = document.getElementById("verifyProgressPct");
    var verifyStatusDetails = document.getElementById("verifyStatusDetails");
    var verifyResults = document.getElementById("verifyResults");
    var verifyCloseBtn = document.getElementById("verifyPopupClose");
    var verifyModeBtns = document.querySelectorAll(".verify-mode-btn");
    var selectedVerifyMode = "all";
    var verifyPollInterval = null;
    var verifySeenRunning = false;
    var verifyMaxPct = 0;

    var verifyPopupBox = verifyPopup.querySelector(".verify-popup");

    function resetVerifyUI() {
      if (verifyPopupBox) verifyPopupBox.classList.remove("is-busy");
      verifyProgressSection.classList.remove("active");
      verifyResults.classList.remove("active");
      verifyResults.innerHTML = "";
      verifyStartBtn.style.display = "";
      verifyStartBtn.textContent = "Start Verification";
      verifyStartBtn.className = "btn btn-primary";
      verifyCancelBtn.style.display = "none";
      verifyProgressFill2.style.width = "0%";
      verifyProgressPct.textContent = "0%";
      verifyStatusMsg.textContent = "";
      verifyStatusMsg.style.color = "";
      verifyStatusDetails.textContent = "";
      verifyLastList = [];
      verifyCopyBtn.style.display = "none";
      verifySteamBtn.style.display = "none";
      verifySeenRunning = false;
      verifyMaxPct = 0;
      for (var i = 0; i < verifyModeBtns.length; i++)
        verifyModeBtns[i].disabled = false;
    }

    function showVerifyPopup() {
      resetVerifyUI();
      verifyPopup.classList.add("active");
    }
    function hideVerifyPopup() {
      if (verifyPollInterval) {
        clearInterval(verifyPollInterval);
        verifyPollInterval = null;
      }
      verifyPopup.classList.remove("active");
      resetVerifyUI();
    }

    function describeCounts(counts) {
      var parts = [];
      if (counts.missing) parts.push(counts.missing + " missing");
      if (counts.wrongSize) parts.push(counts.wrongSize + " wrong size");
      if (counts.corrupt) parts.push(counts.corrupt + " corrupt");
      return parts.join(", ");
    }

    function countIssues(counts) {
      return counts.missing + counts.wrongSize + counts.corrupt;
    }

    var verifyCopyBtn = document.getElementById("verifyCopyBtn");
    var verifySteamBtn = document.getElementById("verifySteamBtn");
    var verifyLastList = [];

    var VERIFY_ICONS = {
      ok: '<svg viewBox="0 0 24 24"><path d="M5 12.5l4.5 4.5L19 7.5" /></svg>',
      warning:
        '<svg viewBox="0 0 24 24"><path d="M12 8v5M12 16.5v.5" /><path d="M10.3 3.9L2.6 17.5A2 2 0 0 0 4.3 20.5h15.4a2 2 0 0 0 1.7-3L13.7 3.9a2 2 0 0 0-3.4 0z" /></svg>',
      error:
        '<svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="9" /><path d="M9 9l6 6M15 9l-6 6" /></svg>',
    };

    function renderVerifyDetails(text) {
      var parts = String(text || "").split(" | ");
      var html = "";
      for (var i = 0; i < parts.length; i++) {
        if (!parts[i]) continue;
        html +=
          '<span class="' +
          (i === 0 ? "verify-detail-file" : "verify-detail-chip") +
          '">' +
          escapeHtml(parts[i]) +
          "</span>";
      }
      verifyStatusDetails.innerHTML = html;
    }

    function setVerifyActions(required) {
      verifySteamBtn.style.display = required ? "" : "none";
      verifyCopyBtn.style.display = verifyLastList.length ? "" : "none";
    }

    function renderVerifySummary(summary) {
      var required = countIssues(summary.required);
      var optional = countIssues(summary.optional);
      var state = required ? "error" : optional ? "warning" : "ok";
      var title = required
        ? required +
          (required === 1 ? " file needs" : " files need") +
          " repair"
        : optional
          ? "Game files are OK"
          : "All game files are OK";
      var sub = required
        ? "Use Repair with Steam to restore them, then verify again."
        : optional
          ? optional +
            " optional DLC file" +
            (optional === 1 ? " is" : "s are") +
            " missing or different. The base game will still run."
          : summary.total + " files checked, nothing to fix.";
      var html =
        '<div class="verify-summary ' +
        state +
        '"><div class="verify-summary-icon">' +
        VERIFY_ICONS[state] +
        '</div><div class="verify-summary-text"><div class="verify-summary-title">' +
        escapeHtml(title) +
        '</div><div class="verify-summary-sub">' +
        escapeHtml(sub) +
        '</div></div></div><div class="verify-stats"><div class="verify-stat ok"><b>' +
        summary.ok +
        "</b><span>OK</span></div>";
      var all = {
        missing: summary.required.missing + summary.optional.missing,
        corrupt: summary.required.corrupt + summary.optional.corrupt,
        wrongSize: summary.required.wrongSize + summary.optional.wrongSize,
      };
      html +=
        '<div class="verify-stat' +
        (all.missing ? " bad" : "") +
        '"><b>' +
        all.missing +
        "</b><span>Missing</span></div>";
      html +=
        '<div class="verify-stat' +
        (all.corrupt ? " bad" : "") +
        '"><b>' +
        all.corrupt +
        "</b><span>Corrupt</span></div>";
      html +=
        '<div class="verify-stat' +
        (all.wrongSize ? " bad" : "") +
        '"><b>' +
        all.wrongSize +
        "</b><span>Wrong size</span></div></div>";
      if (summary.components && summary.components.length) {
        html += '<div class="verify-summary-components">';
        for (var i = 0; i < summary.components.length; i++) {
          var comp = summary.components[i];
          html +=
            '<span class="verify-chip ' +
            (comp.optional ? "warning" : "error") +
            '">' +
            escapeHtml(comp.name) +
            ": " +
            escapeHtml(describeCounts(comp)) +
            "</span>";
        }
        html += "</div>";
      }
      return html;
    }

    function showVerifyResults(changedFiles, message, summary) {
      verifyProgressSection.classList.remove("active");
      verifyResults.classList.add("active");
      verifyLastList = changedFiles || [];
      var html = summary
        ? renderVerifySummary(summary)
        : '<div class="verify-summary ok"><div class="verify-summary-icon">' +
          VERIFY_ICONS.ok +
          '</div><div class="verify-summary-text"><div class="verify-summary-title">All game files are OK</div></div></div>';
      if (verifyLastList.length) {
        html += '<div class="verify-files">';
        for (var i = 0; i < verifyLastList.length; i++) {
          var raw = verifyLastList[i];
          var isWarning = raw.indexOf("[warning]") === 0;
          var display = raw.replace(/^\[(warning|error)\]\s*/, "");
          var m =
            /^(.*) \((missing|wrong size|corrupt|unreadable) - ([^)]*)\)$/.exec(
              display
            );
          var path = m ? m[1] : display;
          var kind = m ? m[2] : "issue";
          var comp = m ? m[3] : "";
          html +=
            '<div class="verify-file ' +
            (isWarning ? "warning" : "error") +
            '"><span class="verify-file-tag">' +
            escapeHtml(kind) +
            '</span><span class="verify-file-path" title="' +
            escapeHtml(path) +
            '">' +
            escapeHtml(path) +
            '</span><span class="verify-file-comp">' +
            escapeHtml(comp) +
            "</span></div>";
        }
        html += "</div>";
      }
      verifyResults.innerHTML = html;
      setVerifyActions(summary ? countIssues(summary.required) > 0 : false);
    }

    verifyCopyBtn.onclick = function () {
      var text = [];
      for (var i = 0; i < verifyLastList.length; i++)
        text.push(verifyLastList[i].replace(/^\[(warning|error)\]\s*/, ""));
      try {
        if (window.clipboardData)
          window.clipboardData.setData("Text", text.join("\r\n"));
        else if (navigator.clipboard)
          navigator.clipboard.writeText(text.join("\n"));
        showToast("File list copied");
      } catch (e) {}
    };

    verifySteamBtn.onclick = function () {
      try {
        getExternal().openUrl("steam://validate/311210");
        showToast("Steam is validating Black Ops III");
      } catch (e) {}
    };

    document.getElementById("verifyBtn").onclick = function () {
      showVerifyPopup();
    };

    verifyCloseBtn.onclick = function () {
      try {
        var ex = getExternal();
        if (ex && ex.cancelVerify) ex.cancelVerify();
      } catch (e) {}
      hideVerifyPopup();
    };

    verifyPopup.onclick = function (e) {
      if (e.target === verifyPopup && !verifyPollInterval) {
        try {
          var ex = getExternal();
          if (ex && ex.cancelVerify) ex.cancelVerify();
        } catch (e2) {}
        hideVerifyPopup();
      }
    };

    for (var vi = 0; vi < verifyModeBtns.length; vi++) {
      (function (btn) {
        btn.onclick = function () {
          for (var j = 0; j < verifyModeBtns.length; j++)
            verifyModeBtns[j].classList.remove("selected");
          btn.classList.add("selected");
          selectedVerifyMode = btn.getAttribute("data-mode");
        };
      })(verifyModeBtns[vi]);
    }

    verifyCancelBtn.onclick = function () {
      try {
        var ex = getExternal();
        if (ex && ex.cancelVerify) ex.cancelVerify();
      } catch (e) {}
      verifyCancelBtn.disabled = true;
    };

    function startVerify() {
      try {
        var ex = getExternal();
        if (!ex) {
          showMessage("Error", "Verification not available.");
          return;
        }
        var result = ex.verifyGameFiles(selectedVerifyMode);
        if (result === "already_running") {
          showMessage("Verify", "Verification is already running.");
          return;
        }
        verifySeenRunning = false;
        verifyResults.classList.remove("active");
        verifyResults.innerHTML = "";
        if (verifyPopupBox) verifyPopupBox.classList.add("is-busy");
        verifyLastList = [];
        verifyCopyBtn.style.display = "none";
        verifySteamBtn.style.display = "none";
        verifyMaxPct = 0;
        verifyStartBtn.style.display = "none";
        verifyCancelBtn.style.display = "";
        verifyCancelBtn.disabled = false;
        verifyProgressSection.classList.add("active");
        for (var k = 0; k < verifyModeBtns.length; k++)
          verifyModeBtns[k].disabled = true;

        verifyPollInterval = setInterval(function () {
          try {
            var ex2 = getExternal();
            if (!ex2 || !ex2.getVerifyStatus) return;
            var raw = ex2.getVerifyStatus();
            var st = typeof raw === "string" ? JSON.parse(raw) : raw;
            if (st.running) verifySeenRunning = true;
            if (!st.running && st.progress >= 100) verifySeenRunning = true;
            if (
              !st.running &&
              !verifySeenRunning &&
              st.message &&
              st.message.length > 0
            ) {
              clearInterval(verifyPollInterval);
              verifyPollInterval = null;
              verifyCancelBtn.style.display = "none";
              verifyStatusMsg.textContent = st.message;
              verifyStatusMsg.style.color = "#ef4444";
              verifyStartBtn.style.display = "";
              verifyStartBtn.textContent = "Close";
              verifyStartBtn.onclick = function () {
                hideVerifyPopup();
                verifyStartBtn.onclick = startVerify;
                verifyStartBtn.textContent = "Start Verification";
              };
              for (var k = 0; k < verifyModeBtns.length; k++)
                verifyModeBtns[k].disabled = false;
              return;
            }
            if (!verifySeenRunning) return;
            var rawPct = Math.min(st.progress || 0, 100);
            if (rawPct > verifyMaxPct) verifyMaxPct = rawPct;
            var pct = verifyMaxPct;
            verifyStatusMsg.textContent = st.message || "";
            if (
              st.message &&
              (st.message.indexOf("missing") !== -1 ||
                st.message.indexOf("wrong size") !== -1 ||
                st.message.indexOf("Not installed") !== -1 ||
                st.message.indexOf("No files found") !== -1)
            ) {
              verifyStatusMsg.style.color = "#ef4444";
            } else {
              verifyStatusMsg.style.color = "";
            }
            verifyProgressFill2.style.width = pct.toFixed(1) + "%";
            verifyProgressPct.textContent = pct.toFixed(1) + "%";
            renderVerifyDetails(st.details);
            if (!st.running && st.progress >= 100) {
              clearInterval(verifyPollInterval);
              verifyPollInterval = null;
              verifyCancelBtn.style.display = "none";
              verifyProgressFill2.style.width = "100%";
              verifyProgressPct.textContent = "100%";
              var isBaseline =
                st.message && st.message.indexOf("Baseline") !== -1;
              if (isBaseline) {
                verifyResults.classList.add("active");
                verifyResults.innerHTML =
                  '<div class="verify-results-ok">&#10004; ' +
                  escapeHtml(st.message) +
                  "</div>";
              } else {
                if (st.summary) {
                  var requiredIssues = countIssues(st.summary.required);
                  var optionalIssues = countIssues(st.summary.optional);
                  verifyStatusMsg.textContent = requiredIssues
                    ? "Some game files need fixing"
                    : optionalIssues
                      ? "Game files are OK, some optional DLC files are missing"
                      : "All game files are OK";
                  verifyStatusMsg.style.color = requiredIssues
                    ? "#ef4444"
                    : optionalIssues
                      ? "#eab308"
                      : "#22c55e";
                }
                showVerifyResults(
                  st.changedFiles || [],
                  st.message,
                  st.summary
                );
              }
              for (var k = 0; k < verifyModeBtns.length; k++)
                verifyModeBtns[k].disabled = false;
              verifyStartBtn.textContent = "Verify Again";
              verifyStartBtn.className =
                verifySteamBtn.style.display === "" ? "btn" : "btn btn-primary";
              verifyStartBtn.style.display = "";
              verifyStartBtn.onclick = startVerify;
            } else if (
              !st.running &&
              st.message &&
              (st.message.indexOf("Cancelled") !== -1 ||
                st.message.indexOf("No game files") !== -1)
            ) {
              clearInterval(verifyPollInterval);
              verifyPollInterval = null;
              verifyCancelBtn.style.display = "none";
              verifyStartBtn.style.display = "";
              verifyStartBtn.textContent = "Start Verification";
              verifyStartBtn.onclick = startVerify;
              verifyProgressSection.classList.remove("active");
              if (verifyPopupBox) verifyPopupBox.classList.remove("is-busy");
              for (var k = 0; k < verifyModeBtns.length; k++)
                verifyModeBtns[k].disabled = false;
            }
          } catch (e) {}
        }, 200);
      } catch (e) {
        showMessage(
          "Error",
          "Failed to start verification: " + (e.message || "")
        );
      }
    }

    verifyStartBtn.onclick = startVerify;
  })();

  document.getElementById("playBtn").onclick = function () {
    try {
      refreshGameDvars();
      var opts = window.getSelectedLaunchOption();

      var selectedVersion = _selectedVersion || "latest";
      var exeName = "";
      var exeUrl = "";

      if (selectedVersion !== "latest" && _versionsData[selectedVersion]) {
        exeName = _versionsData[selectedVersion].name;
        exeUrl = _versionsData[selectedVersion].url;
        if (
          selectedVersion !== "beta" &&
          opts.toLowerCase().indexOf("-noupdate") === -1
        ) {
          opts = (opts + " -noupdate").trim();
        }
      }

      var launchOptionTokens = opts.toLowerCase().split(/\s+/);
      var hasKeepLauncher =
        launchOptionTokens.indexOf("keep-launcher") !== -1 ||
        launchOptionTokens.indexOf("keeplauncher") !== -1;
      var keepLauncher = hasKeepLauncher || !getSetting("closeLauncher");
      if (window._workshopPollInterval && !keepLauncher) {
        showConfirm(
          "Download in progress",
          "A workshop download is in progress. Keep the launcher open while you play?",
          function () {
            try {
              if (exeName && exeUrl) {
                getExternal().launchGame(
                  window.getPlayerName(),
                  opts,
                  exeName,
                  exeUrl
                );
              } else {
                getExternal().launchGame(window.getPlayerName(), opts);
              }
            } catch (e2) {}
          }
        );
        return;
      }

      if (keepLauncher) {
        if (exeName && exeUrl) {
          getExternal().launchGame(
            window.getPlayerName(),
            opts,
            exeName,
            exeUrl
          );
        } else {
          getExternal().launchGame(window.getPlayerName(), opts);
        }
        return;
      }

      if (exeName && exeUrl) {
        getExternal().runGame(window.getPlayerName(), opts, exeName, exeUrl);
      } else {
        getExternal().runGame(window.getPlayerName(), opts);
      }
    } catch (e) {}
  };

  function setupPathBtn(btnId, pathDisplayIds) {
    var btn = document.getElementById(btnId);
    if (!btn) return;
    btn.onclick = function () {
      try {
        var ex = getExternal();
        if (!ex || !ex.openFolderPicker) return;
        var r = ex.openFolderPicker();
        if (r === "busy") return;
        btn.disabled = true;
        var poll = setInterval(function () {
          try {
            var ex2 = getExternal();
            if (!ex2 || !ex2.getFolderPickerResult) {
              clearInterval(poll);
              btn.disabled = false;
              return;
            }
            var result = ex2.getFolderPickerResult();
            if (result === "pending") return;
            clearInterval(poll);
            btn.disabled = false;
            if (result === "cancelled") return;
            if (result === "invalid") {
              showMessage(
                "Invalid Folder",
                "The selected folder does not contain BlackOps3.exe."
              );
              return;
            }
            location.reload();
          } catch (e) {
            clearInterval(poll);
            btn.disabled = false;
          }
        }, 200);
      } catch (e) {
        btn.disabled = false;
      }
    };
  }

  setupPathBtn("setPathBtn", ["currentPathDisplay", "settingsPathDisplay"]);
  setupPathBtn("settingsChangePathBtn", [
    "currentPathDisplay",
    "settingsPathDisplay",
  ]);

  var settingsTabs = document.querySelectorAll(".settings-tab");
  var settingsTabContents = document.querySelectorAll(".settings-tab-content");
  for (var sti = 0; sti < settingsTabs.length; sti++) {
    (function (tab) {
      tab.onclick = function () {
        var target = tab.getAttribute("data-stab");
        for (var j = 0; j < settingsTabs.length; j++)
          settingsTabs[j].classList.remove("active");
        for (var j = 0; j < settingsTabContents.length; j++)
          settingsTabContents[j].classList.remove("active");
        tab.classList.add("active");
        var contentEl = document.querySelector(
          '.settings-tab-content[data-stab="' + target + '"]'
        );
        if (contentEl) contentEl.classList.add("active");
        if (target === "binds") loadBinds();
      };
    })(settingsTabs[sti]);
  }

  var bindKeyInput = document.getElementById("bindKeyInput");
  var bindCommandInput = document.getElementById("bindCommandInput");
  var bindSaveBtn = document.getElementById("bindSaveBtn");
  var bindList = document.getElementById("bindList");

  function loadBinds() {
    if (!bindList) return;
    bindList.innerHTML = "";
    var binds = [];
    try {
      var ex = getExternal();
      if (ex && ex.readBinds) binds = JSON.parse(ex.readBinds() || "[]");
    } catch (e) {}
    if (!binds.length) {
      var empty = document.createElement("div");
      empty.className = "bind-empty";
      empty.textContent = "No custom binds saved.";
      bindList.appendChild(empty);
      return;
    }
    for (var bi = 0; bi < binds.length; bi++) {
      (function (bind) {
        var row = document.createElement("div");
        row.className = "bind-row";
        var key = document.createElement("span");
        key.className = "bind-row-key";
        key.textContent = bind.key;
        var command = document.createElement("span");
        command.className = "bind-row-command";
        command.textContent = bind.command;
        var actions = document.createElement("div");
        actions.className = "bind-row-actions";
        var edit = document.createElement("button");
        edit.type = "button";
        edit.className = "btn";
        edit.textContent = "Edit";
        edit.onclick = function () {
          bindKeyInput.value = bind.key;
          bindCommandInput.value = bind.command;
          bindCommandInput.focus();
        };
        var remove = document.createElement("button");
        remove.type = "button";
        remove.className = "btn btn-danger";
        remove.textContent = "Remove";
        remove.onclick = function () {
          try {
            var ex = getExternal();
            if (ex && ex.removeBind && ex.removeBind(bind.key) === "ok")
              loadBinds();
            else showMessage("Binds", "Could not remove this bind.");
          } catch (e) {
            showMessage("Binds", "Could not remove this bind.");
          }
        };
        actions.appendChild(edit);
        actions.appendChild(remove);
        row.appendChild(key);
        row.appendChild(command);
        row.appendChild(actions);
        bindList.appendChild(row);
      })(binds[bi]);
    }
  }

  function saveBind() {
    var key = (bindKeyInput.value || "").replace(/^\s+|\s+$/g, "");
    var command = (bindCommandInput.value || "").replace(/^\s+|\s+$/g, "");
    if (!key || !command) {
      showMessage("Binds", "Enter both a key and a command.");
      return;
    }
    try {
      var ex = getExternal();
      var result = ex && ex.saveBind ? ex.saveBind(key, command) : "error";
      if (result === "invalid_key") {
        showMessage(
          "Binds",
          "The key must not contain spaces, quotes, or semicolons."
        );
        return;
      }
      if (result === "invalid_command") {
        showMessage(
          "Binds",
          "The command must not contain quotes or line breaks."
        );
        return;
      }
      if (result !== "ok") {
        showMessage("Binds", "Could not save the binds file.");
        return;
      }
      bindKeyInput.value = "";
      bindCommandInput.value = "";
      loadBinds();
    } catch (e) {
      showMessage("Binds", "Could not save the binds file.");
    }
  }

  if (bindSaveBtn) bindSaveBtn.onclick = saveBind;
  if (bindCommandInput) {
    bindCommandInput.onkeydown = function (e) {
      if (e.key === "Enter" || e.keyCode === 13) saveBind();
    };
  }

  var diagnosticsResults = document.getElementById("diagnosticsResults");
  var diagnosticsRunBtn = document.getElementById("diagnosticsRunBtn");
  var diagnosticsState = document.getElementById("diagnosticsState");

  var DIAG_ICONS = {
    ok: '<svg viewBox="0 0 24 24"><path d="M5 12.5l4.5 4.5L19 7.5" /></svg>',
    warning:
      '<svg viewBox="0 0 24 24"><path d="M12 8v5M12 16.5v.5" /><path d="M10.3 3.9L2.6 17.5A2 2 0 0 0 4.3 20.5h15.4a2 2 0 0 0 1.7-3L13.7 3.9a2 2 0 0 0-3.4 0z" /></svg>',
    error:
      '<svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="9" /><path d="M9 9l6 6M15 9l-6 6" /></svg>',
  };

  function runDiagnostics() {
    if (!diagnosticsResults) return;
    diagnosticsResults.innerHTML =
      '<div class="diagnostics-empty">Checking installation...</div>';
    if (diagnosticsRunBtn) {
      diagnosticsRunBtn.disabled = true;
      diagnosticsRunBtn.textContent = "Checking...";
    }
    if (diagnosticsState) diagnosticsState.textContent = "Running";
    callBridgeAsync("runDiagnostics", null, function (raw) {
      try {
        if (raw === null || raw === undefined)
          throw new Error("Native launcher bridge is unavailable");
        var report = JSON.parse(raw || "{}");
        var checks = report.checks || [];
        var counts = { ok: 0, warning: 0, error: 0 };
        for (var ci = 0; ci < checks.length; ci++) {
          var st = checks[ci].status;
          if (st === "ok") counts.ok++;
          else if (st === "error") counts.error++;
          else counts.warning++;
        }
        var overall =
          counts.error > 0 ? "error" : counts.warning > 0 ? "warning" : "ok";
        var headline =
          overall === "ok"
            ? "Everything looks good"
            : overall === "error"
              ? counts.error +
                (counts.error === 1 ? " problem needs" : " problems need") +
                " attention"
              : counts.warning +
                (counts.warning === 1 ? " item to review" : " items to review");
        var html =
          '<div class="diag-summary ' +
          overall +
          '"><div class="diag-summary-icon">' +
          DIAG_ICONS[overall] +
          '</div><div class="diag-summary-text"><div class="diag-summary-title">' +
          escapeHtml(headline) +
          '</div><div class="diag-summary-paths"><span>Game</span>' +
          escapeHtml(report.gamePath || "Unknown") +
          "<span>Data</span>" +
          escapeHtml(report.appDataPath || "Unknown") +
          '</div></div><div class="diag-counts"><span class="ok">' +
          counts.ok +
          " passed</span>" +
          (counts.warning
            ? '<span class="warning">' +
              counts.warning +
              (counts.warning === 1 ? " warning" : " warnings") +
              "</span>"
            : "") +
          (counts.error
            ? '<span class="error">' +
              counts.error +
              (counts.error === 1 ? " error" : " errors") +
              "</span>"
            : "") +
          "</div></div>";
        var order = { error: 0, warning: 1, ok: 2 };
        var sorted = checks.slice(0).sort(function (x, y) {
          var ox = order[x.status] !== undefined ? order[x.status] : 1;
          var oy = order[y.status] !== undefined ? order[y.status] : 1;
          return ox - oy;
        });
        for (var di = 0; di < sorted.length; di++) {
          var check = sorted[di];
          var status =
            check.status === "ok" || check.status === "error"
              ? check.status
              : "warning";
          html +=
            '<div class="diagnostic-item ' +
            status +
            '"><span class="diagnostic-marker">' +
            DIAG_ICONS[status] +
            '</span><div class="diagnostic-text"><div class="diagnostic-name">' +
            escapeHtml(check.name || "Check") +
            '</div><div class="diagnostic-details">' +
            escapeHtml(check.details || "") +
            '</div></div><span class="diagnostic-badge">' +
            (status === "ok"
              ? "Pass"
              : status === "error"
                ? "Error"
                : "Warning") +
            "</span></div>";
        }
        diagnosticsResults.innerHTML = checks.length
          ? html
          : '<div class="diagnostics-empty">No diagnostic results were returned.</div>';
        if (diagnosticsState) diagnosticsState.textContent = "Complete";
        if (diagnosticsResults.scrollIntoView)
          diagnosticsResults.scrollIntoView(false);
      } catch (e) {
        diagnosticsResults.innerHTML =
          '<div class="diagnostics-empty">Diagnostics could not run.</div>';
        if (diagnosticsState) diagnosticsState.textContent = "Failed";
        showMessage(
          "Diagnostics",
          "The launcher could not run diagnostics. Make sure the executable and launcher data are from the same build."
        );
      } finally {
        if (diagnosticsRunBtn) {
          diagnosticsRunBtn.disabled = false;
          diagnosticsRunBtn.textContent = "Run Diagnostics";
        }
      }
    });
  }

  if (diagnosticsRunBtn) diagnosticsRunBtn.onclick = runDiagnostics;

  var diagnosticsRepairWorkshopBtn = document.getElementById(
    "diagnosticsRepairWorkshopBtn"
  );
  if (diagnosticsRepairWorkshopBtn) {
    diagnosticsRepairWorkshopBtn.onclick = function () {
      try {
        if (getExternal().repairWorkshopFolders() === "ok") {
          showMessage(
            "Diagnostics",
            "Workshop and profile folders were repaired."
          );
          runDiagnostics();
        } else {
          showMessage(
            "Diagnostics",
            "Some folders could not be created. Check folder permissions."
          );
        }
      } catch (e) {
        showMessage("Diagnostics", "Workshop folders could not be repaired.");
      }
    };
  }

  var diagnosticsVerifyBtn = document.getElementById("diagnosticsVerifyBtn");
  if (diagnosticsVerifyBtn) {
    diagnosticsVerifyBtn.onclick = function () {
      var verifyBtn = document.getElementById("verifyBtn");
      if (verifyBtn) verifyBtn.click();
    };
  }

  var diagnosticsClearProfileBtn = document.getElementById(
    "diagnosticsClearProfileBtn"
  );
  if (diagnosticsClearProfileBtn) {
    diagnosticsClearProfileBtn.onclick = function () {
      showConfirm(
        "Clear Profile Data",
        "Delete boiii_players? This removes saves, settings, and custom binds. A backup is saved first, so you can restore it from Profile Backups.",
        function () {
          callBridgeAsync("clearProfileData", null, function (result) {
            try {
              if (result === "game_running")
                showMessage(
                  "Clear Profile Data",
                  "Close the game before clearing profile data."
                );
              else if (result === "ok") {
                loadBinds();
                loadProfileBackups();
                showMessage(
                  "Clear Profile Data",
                  "Profile data was removed. New defaults will be created on next launch."
                );
                runDiagnostics();
              } else
                showMessage(
                  "Clear Profile Data",
                  "Profile data could not be removed."
                );
            } catch (e) {
              showMessage(
                "Clear Profile Data",
                "Profile data could not be removed."
              );
            }
          });
        }
      );
    };
  }

  function addStorageRow(container, label, value, action) {
    var row = document.createElement("div");
    row.className = "storage-row";
    var name = document.createElement("div");
    name.className = "diagnostic-name";
    name.textContent = label;
    row.appendChild(name);
    var size = document.createElement("div");
    size.className = "diagnostic-details";
    size.textContent = value;
    row.appendChild(size);
    if (action) row.appendChild(action);
    container.appendChild(row);
  }

  var storageResults = document.getElementById("storageResults");
  function checkStorage() {
    if (!storageResults) return;
    storageResults.innerHTML =
      '<div class="diagnostics-empty">Checking storage...</div>';
    callBridgeAsync("getStorageUsage", null, function (raw) {
      try {
        if (raw === null || raw === undefined)
          throw new Error("Native launcher bridge is unavailable");
        var usage = JSON.parse(raw || "{}");
        storageResults.innerHTML = "";
        addStorageRow(
          storageResults,
          "Crash reports",
          usage.crashCount +
            " files, " +
            usage.crashSize +
            " (" +
            usage.oldCrashCount +
            " older than 7 days, " +
            usage.oldCrashSize +
            ")"
        );
        addStorageRow(storageResults, "Logs", usage.logsSize);
        addStorageRow(storageResults, "Profile backups", usage.backupsSize);
        var items = usage.items || [];
        for (var si = 0; si < items.length; si++)
          addStorageRow(storageResults, items[si].name, items[si].size);
      } catch (e) {
        storageResults.innerHTML =
          '<div class="diagnostics-empty">Storage could not be checked.</div>';
      }
    });
  }

  var storageCheckBtn = document.getElementById("storageCheckBtn");
  if (storageCheckBtn) storageCheckBtn.onclick = checkStorage;

  var storageCleanBtn = document.getElementById("storageCleanBtn");
  if (storageCleanBtn) {
    storageCleanBtn.onclick = function () {
      showConfirm(
        "Delete Crash Reports",
        "Delete crash reports older than 7 days? Recent ones are kept in case you still need to send them.",
        function () {
          callBridgeAsync("deleteOldCrashReports", null, function (raw) {
            try {
              if (raw === null || raw === undefined)
                throw new Error("Native launcher bridge is unavailable");
              var parts = (raw || "0").split(" ");
              var count = parseInt(parts[0], 10) || 0;
              showMessage(
                "Delete Crash Reports",
                count
                  ? "Deleted " +
                      count +
                      " crash reports, freeing " +
                      parts.slice(1).join(" ") +
                      "."
                  : "There were no crash reports older than 7 days."
              );
              checkStorage();
            } catch (e) {
              showMessage(
                "Delete Crash Reports",
                "Crash reports could not be deleted."
              );
            }
          });
        },
        "Delete"
      );
    };
  }

  var profileBackupList = document.getElementById("profileBackupList");
  function loadProfileBackups() {
    if (!profileBackupList) return;
    var backups = [];
    try {
      backups = JSON.parse(getExternal().listProfileBackups() || "[]");
    } catch (e) {}
    profileBackupList.innerHTML = "";
    if (!backups.length) {
      profileBackupList.innerHTML =
        '<div class="diagnostics-empty">No backups yet.</div>';
      return;
    }
    for (var bi = 0; bi < backups.length; bi++) {
      var restoreBtn = document.createElement("button");
      restoreBtn.type = "button";
      restoreBtn.className = "btn";
      restoreBtn.textContent = "Restore";
      restoreBtn.onclick = (function (file) {
        return function () {
          showConfirm(
            "Restore Profile",
            "Replace boiii_players with " +
              file +
              "? Your current profile is backed up first.",
            function () {
              callBridgeAsync("restoreProfileBackup", file, function (result) {
                if (result === "game_running")
                  showMessage(
                    "Restore Profile",
                    "Close the game before restoring a profile."
                  );
                else if (result === "ok") {
                  loadBinds();
                  showMessage("Restore Profile", "Profile restored.");
                } else
                  showMessage(
                    "Restore Profile",
                    "The profile could not be restored from this backup."
                  );
                loadProfileBackups();
              });
            },
            "Restore"
          );
        };
      })(backups[bi].file);
      addStorageRow(
        profileBackupList,
        backups[bi].file,
        backups[bi].size,
        restoreBtn
      );
    }
  }

  var profileBackupBtn = document.getElementById("profileBackupBtn");
  if (profileBackupBtn) {
    profileBackupBtn.onclick = function () {
      profileBackupBtn.disabled = true;
      callBridgeAsync("backUpProfile", null, function (file) {
        profileBackupBtn.disabled = false;
        showMessage(
          "Back Up Profile",
          file
            ? "Profile backed up to " + file + "."
            : "There is no profile data to back up yet."
        );
        loadProfileBackups();
      });
    };
  }

  var profileBackupsFolderBtn = document.getElementById(
    "profileBackupsFolderBtn"
  );
  if (profileBackupsFolderBtn) {
    profileBackupsFolderBtn.onclick = function () {
      try {
        getExternal().openBackupsFolder();
      } catch (e) {}
    };
  }

  loadProfileBackups();

  var SETTINGS_DEFAULTS = {
    closeLauncher: true,
    autoUpdate: true,
    autoRefresh: true,
    reducedMotion: false,
    assetLimits: true,
    disableAssetPools: false,
    reduceStutter: false,
    skipIntro: false,
    skipAllIntros: false,
    textPalette: "1",
    xpBar: false,
    welcomeDone: false,
    friendsOnly: false,
    vsync: false,
    drawFps: false,
    smoothFramerate: false,
    unlockGfx: false,
    fullVram: false,
  };

  var ASSET_POOL_DEFAULTS = {
    ap_physpreset: 0x113,
    ap_physconstraints: 0x80,
    ap_destructibledef: 0x80,
    ap_xanim: 0x6270,
    ap_xmodel: 0x2c00,
    ap_xmodelmesh: 0x8c00,
    ap_material: 0x5800,
    ap_computeshaderset: 0x100,
    ap_techset: 0x400,
    ap_image: 0xc000,
    ap_sound: 0x20,
    ap_sound_patch: 0x10,
    ap_col_map: 0x2,
    ap_com_map: 0x2,
    ap_game_map: 0x2,
    ap_map_ents: 0x2,
    ap_gfx_map: 0x2,
    ap_lightdef: 0x20,
    ap_lensflaredef: 0x46,
    ap_ui_map: 0x00,
    ap_font: 0x10,
    ap_fonticon: 0x10,
    ap_localize: 0x6400,
    ap_weapon: 0x600,
    ap_weapondef: 0x00,
    ap_weaponvariant: 0x00,
    ap_weaponfull: 0x00,
    ap_cgmediatable: 0x5,
    ap_playersoundstable: 0x10,
    ap_playerfxtable: 0x10,
    ap_sharedweaponsounds: 0x40,
    ap_attachment: 0x80,
    ap_attachmentunique: 0x864,
    ap_weaponcamo: 0x200,
    ap_customizationtable: 0x8,
    ap_customizationtable_feimages: 0x8,
    ap_customizationtablecolor: 0x400,
    ap_snddriverglobals: 0x1,
    ap_fx: 0x7d0,
    ap_tagfx: 0x40,
    ap_client_fx: 0x400,
    ap_client_tagfx: 0x40,
    ap_klf: 0x46,
    ap_impactsfxtable: 0x100,
    ap_impactsoundstable: 0x40,
    ap_player_character: 0x8,
    ap_aitype: 0x60,
    ap_character: 0x96,
    ap_xmodelalias: 0x30,
    ap_rawfile: 0x1388,
    ap_stringtable: 0xdc,
    ap_structuredtable: 0x69,
    ap_leaderboarddef: 0x100,
    ap_ddl: 0x40,
    ap_glasses: 0x2,
    ap_texturelist: 0x8,
    ap_scriptparsetree: 0x47e,
    ap_keyvaluepairs: 0x40,
    ap_vehicle: 0x40,
    ap_addon_map_ents: 0x1,
    ap_tracer: 0x64,
    ap_slug: 0x5,
    ap_surfacefxtable: 0x40,
    ap_surfacesounddef: 0x100,
    ap_footsteptable: 0x20,
    ap_entityfximpacts: 0x100,
    ap_entitysoundimpacts: 0x100,
    ap_zbarrier: 0x10,
    ap_vehiclefxdef: 0x20,
    ap_vehiclesounddef: 0x20,
    ap_typeinfo: 0x00,
    ap_scriptbundle: 0x400,
    ap_scriptbundlelist: 0x40,
    ap_rumble: 0x118,
    ap_bulletpenetration: 0x1,
    ap_locdmgtable: 0x1,
    ap_aimtable: 0xc,
    ap_animselectortable: 0x40,
    ap_animmappingtable: 0x40,
    ap_animstatemachine: 0x40,
    ap_behaviortree: 0x40,
    ap_behaviorstatemachine: 0x80,
    ap_ttf: 0x30,
    ap_sanim: 0x400,
    ap_lightdescription: 0x226,
    ap_shellshock: 0x40,
    ap_xcam: 0x214,
    ap_bgcache: 0x20,
    ap_texturecombo: 0x10,
    ap_flametable: 0x10,
    ap_bitfield: 0x34,
    ap_attachmentcosmeticvariant: 0x280,
    ap_maptable: 0x19,
    ap_maptableloadingimages: 0x19,
    ap_medal: 0x300,
    ap_medaltable: 0x20,
    ap_objective: 0x100,
    ap_objectivelist: 0x40,
    ap_umbra_tome: 0x00,
    ap_navmesh: 0x2,
    ap_navvolume: 0x2,
    ap_binaryhtml: 0x800,
    ap_laser: 0x32,
    ap_beam: 0x32,
    ap_streamerhint: 0x32,
  };

  function loadAllSettings() {
    var settings = {};
    try {
      var stored = localStorage.getItem("boiii_settings");
      if (stored) settings = JSON.parse(stored);
    } catch (e) {}
    try {
      var ex = getExternal();
      var nativeSettings =
        ex && ex.readLauncherSettings ? ex.readLauncherSettings() : "";
      if (nativeSettings) settings = JSON.parse(nativeSettings);
    } catch (e) {}
    var merged = {};
    for (var k in SETTINGS_DEFAULTS) {
      merged[k] = settings.hasOwnProperty(k)
        ? settings[k]
        : SETTINGS_DEFAULTS[k];
    }
    return merged;
  }

  function saveAllSettings(settings) {
    var data = JSON.stringify(settings);
    try {
      localStorage.setItem("boiii_settings", data);
    } catch (e) {}
    try {
      var ex = getExternal();
      if (ex && ex.saveLauncherSettings) ex.saveLauncherSettings(data);
    } catch (e) {}
  }

  function getSetting(key) {
    var s = loadAllSettings();
    return s.hasOwnProperty(key) ? s[key] : SETTINGS_DEFAULTS[key];
  }

  function setSetting(key, value) {
    var s = loadAllSettings();
    s[key] = value;
    saveAllSettings(s);
  }

  function applySettingsToUI() {
    var s = loadAllSettings();
    if (document.body) {
      if (s.reducedMotion) document.body.classList.add("reduced-motion");
      else document.body.classList.remove("reduced-motion");
    }
    var allToggles = document.querySelectorAll(
      ".settings-toggle[data-setting]"
    );
    for (var i = 0; i < allToggles.length; i++) {
      var key = allToggles[i].getAttribute("data-setting");
      if (s[key]) {
        allToggles[i].classList.add("active");
      } else {
        allToggles[i].classList.remove("active");
      }
    }
    var paletteSelect = document.getElementById("textPalette");
    if (paletteSelect) paletteSelect.value = s.textPalette;
    var palettes = document.querySelectorAll("#welcomePopup .palette-card");
    for (var pi = 0; pi < palettes.length; pi++) {
      var chosen = palettes[pi].getAttribute("data-palette") === s.textPalette;
      if (chosen) palettes[pi].classList.add("active");
      else palettes[pi].classList.remove("active");
      palettes[pi].setAttribute("aria-pressed", chosen ? "true" : "false");
    }
  }

  var allSettingToggles = document.querySelectorAll(
    ".settings-toggle[data-setting]"
  );
  for (var ti = 0; ti < allSettingToggles.length; ti++) {
    (function (toggle) {
      toggle.onclick = function () {
        toggle.classList.toggle("active");
        var key = toggle.getAttribute("data-setting");
        var isActive = toggle.classList.contains("active");
        setSetting(key, isActive);
        applySettingsToUI();
        onSettingChanged(key, isActive);
      };
    })(allSettingToggles[ti]);
  }

  function onSettingChanged(key, value) {
    if (key === "reducedMotion" && document.body) {
      if (value) document.body.classList.add("reduced-motion");
      else document.body.classList.remove("reduced-motion");
      if (window.launcherEmbers) window.launcherEmbers.wake();
    }
    try {
      var ex = getExternal();
      if (!ex) return;
      if (key === "reduceStutter" && ex.toggleReduceStutter) {
        ex.toggleReduceStutter(value ? "1" : "0");
      } else if (SETTING_DVARS[key]) {
        setGameDvar(SETTING_DVARS[key], value);
      } else if (key === "friendsOnly" && ex.setGameSetting) {
        ex.setGameSetting("friendsOnly", value ? "1" : "0");
      } else if (key === "vsync" && ex.setGameSetting) {
        ex.setGameSetting("Vsync", value ? "1" : "0");
      } else if (key === "drawFps" && ex.setGameSetting) {
        ex.setGameSetting("DrawFPS", value ? "1" : "0");
      } else if (key === "smoothFramerate" && ex.setGameSetting) {
        ex.setGameSetting("SmoothFramerate", value ? "1" : "0");
      } else if (key === "unlockGfx" && ex.setGameSetting) {
        ex.setGameSetting("RestrictGraphicsOptions", value ? "0" : "1");
      } else if (key === "fullVram" && ex.setGameSetting) {
        if (value) {
          ex.setGameSetting("VideoMemory", "1");
          ex.setGameSetting("StreamMinResident", "0");
        } else {
          ex.setGameSetting("VideoMemory", "0.75");
          ex.setGameSetting("StreamMinResident", "1");
        }
      } else if (key === "assetLimits") {
        if (ex.setGameSetting)
          ex.setGameSetting("asset_limits_enabled", value ? "1" : "0");
      } else if (key === "disableAssetPools") {
        var fieldset = document.getElementById("assetPoolsFieldset");
        if (fieldset) {
          if (value) {
            fieldset.classList.add("disabled");
          } else {
            fieldset.classList.remove("disabled");
          }
        }
        if (ex.setGameSetting) {
          ex.setGameSetting("disable_asset_pools", value ? "1" : "0");
        }
      }
    } catch (e) {}
  }

  applySettingsToUI();

  (function initWelcome() {
    var popup = document.getElementById("welcomePopup");
    if (!popup || getSetting("welcomeDone")) return;
    var steps = popup.querySelectorAll(".welcome-step");
    var dots = popup.querySelectorAll(".welcome-dot");
    var accept = document.getElementById("welcomeAccept");
    var back = document.getElementById("welcomeBack");
    var next = document.getElementById("welcomeNext");
    var tiles = popup.querySelectorAll(".setup-tile");
    var step = 0;

    function show() {
      for (var t = 0; t < tiles.length; t++) {
        var on =
          document
            .querySelector(tiles[t].getAttribute("data-for"))
            .classList.contains("active") !==
          tiles[t].hasAttribute("data-invert");
        tiles[t].className = "setup-tile" + (on ? " active" : "");
        tiles[t].setAttribute("aria-pressed", on ? "true" : "false");
      }
      for (var i = 0; i < steps.length; i++) {
        steps[i].style.display = i === step ? "block" : "none";
        dots[i].className = "welcome-dot" + (i === step ? " active" : "");
      }
      back.style.visibility = step ? "visible" : "hidden";
      next.textContent = step === steps.length - 1 ? "Done" : "Continue";
      next.disabled = !accept.checked;
    }

    accept.onchange = show;
    back.onclick = function () {
      step--;
      show();
    };
    next.onclick = function () {
      if (step < steps.length - 1) {
        step++;
        show();
        return;
      }
      setSetting("welcomeDone", true);
      popup.classList.remove("active");
    };
    for (var t = 0; t < tiles.length; t++) {
      tiles[t].onclick = function () {
        document.querySelector(this.getAttribute("data-for")).click();
        show();
      };
    }
    var palettes = popup.querySelectorAll(".palette-card");
    for (var i = 0; i < palettes.length; i++) {
      palettes[i].onclick = function () {
        setTextPalette(this.getAttribute("data-palette"));
      };
    }
    show();
    popup.classList.add("active");
  })();

  var textPaletteSelect = document.getElementById("textPalette");
  if (textPaletteSelect)
    textPaletteSelect.addEventListener("change", function () {
      setTextPalette(this.value);
    });

  function setupSettingsInput(inputId, configKey) {
    var input = document.getElementById(inputId);
    if (!input) return;
    input.onchange = function () {
      var val = input.value.replace(/^\s+|\s+$/g, "");
      if (!val) return;
      try {
        var ex = getExternal();
        if (ex && ex.setGameSetting) ex.setGameSetting(configKey, val);
      } catch (e) {}
    };
  }

  setupSettingsInput("settingsResolution", "WindowSize");
  setupSettingsInput("settingsRefreshRate", "RefreshRate");
  setupSettingsInput("settingsFpsLimit", "MaxFPS");
  setupSettingsInput("settingsFov", "FOV");
  setupSettingsInput("settingsMaxLatency", "MaxFrameLatency");

  var displayModeSelect = document.getElementById("settingsDisplayMode");
  if (displayModeSelect) {
    displayModeSelect.onchange = function () {
      try {
        var ex = getExternal();
        if (ex && ex.setGameSetting)
          ex.setGameSetting("FullScreenMode", displayModeSelect.value);
      } catch (e) {}
    };
  }

  var networkPwInput = document.getElementById("settingsNetworkPassword");
  if (networkPwInput) {
    networkPwInput.onchange = function () {
      try {
        var ex = getExternal();
        if (ex && ex.setGameSetting)
          ex.setGameSetting("networkpassword", networkPwInput.value);
      } catch (e) {}
    };
  }

  var netPasswordInput = document.getElementById("settingsNetPassword");
  if (netPasswordInput) {
    netPasswordInput.onchange = function () {
      try {
        var ex = getExternal();
        if (ex && ex.setGameSetting)
          ex.setGameSetting("netpassword", netPasswordInput.value);
      } catch (e) {}
    };
  }

  var workshopRetryInput = document.getElementById("settingsWorkshopRetry");
  if (workshopRetryInput) {
    workshopRetryInput.onchange = function () {
      try {
        var val = parseInt(workshopRetryInput.value, 10);
        if (isNaN(val) || val < 1) val = 1;
        if (val > 1000) val = 1000;
        workshopRetryInput.value = val;
        var ex = getExternal();
        if (ex && ex.setGameSetting)
          ex.setGameSetting("workshop_retry_attempts", String(val));
      } catch (e) {}
    };
  }

  var workshopTimeoutInput = document.getElementById("settingsWorkshopTimeout");
  if (workshopTimeoutInput) {
    workshopTimeoutInput.onchange = function () {
      try {
        var val = parseInt(workshopTimeoutInput.value, 10);
        if (isNaN(val) || val < 60) val = 60;
        if (val > 3600) val = 3600;
        workshopTimeoutInput.value = val;
        var ex = getExternal();
        if (ex && ex.setGameSetting)
          ex.setGameSetting("workshop_timeout", String(val));
      } catch (e) {}
    };
  }

  // Asset pool input handlers
  var allPoolInputs = document.querySelectorAll(".asset-pool-input");
  for (var pi = 0; pi < allPoolInputs.length; pi++) {
    (function (input) {
      input.onchange = function () {
        try {
          var val = parseInt(input.value, 10);
          var minVal = parseInt(input.getAttribute("min"), 10) || 64;
          var poolKey = input.getAttribute("data-pool");
          if (isNaN(val) || val < minVal) val = minVal;
          if (val > 65536) val = 65536;
          input.value = val;
          var ex = getExternal();
          if (ex && ex.setGameSetting) ex.setGameSetting(poolKey, String(val));
        } catch (e) {}
      };
    })(allPoolInputs[pi]);
  }

  // Apply initial disable state for asset pools fieldset
  (function () {
    var disabled = getSetting("disableAssetPools");
    var fieldset = document.getElementById("assetPoolsFieldset");
    if (fieldset && disabled) fieldset.classList.add("disabled");
  })();

  var applyPresetBtn = document.getElementById("settingsApplyPresetBtn");
  if (applyPresetBtn) {
    applyPresetBtn.onclick = function () {
      var presetSelect = document.getElementById("settingsGraphicsPreset");
      if (!presetSelect || !presetSelect.value) return;
      try {
        var ex = getExternal();
        if (ex && ex.applyGraphicsPreset) {
          var result = ex.applyGraphicsPreset(presetSelect.value);
          if (result === "ok") {
            showMessage(
              "Preset Applied",
              "Graphics preset applied successfully. Restart the game for changes to take effect."
            );
            loadGameSettings();
          } else {
            showMessage("Error", "Failed to apply preset: " + result);
          }
        }
      } catch (e) {}
    };
  }

  function loadGameSettings() {
    try {
      var ex = getExternal();
      if (!ex || !ex.getGameSettings) return;
      var json = ex.getGameSettings();
      if (!json) return;
      var s = typeof json === "string" ? JSON.parse(json) : json;
      if (!s) return;

      if (s.FullScreenMode !== undefined && displayModeSelect)
        displayModeSelect.value = String(s.FullScreenMode);
      if (s.WindowSize !== undefined) {
        var el = document.getElementById("settingsResolution");
        if (el) el.value = s.WindowSize;
      }
      if (s.RefreshRate !== undefined) {
        var el = document.getElementById("settingsRefreshRate");
        if (el) el.value = s.RefreshRate;
      }
      if (s.Vsync !== undefined) {
        setSetting("vsync", s.Vsync === "1" || s.Vsync === 1);
        var vt = document.getElementById("settingsVsync");
        if (vt) {
          if (s.Vsync === "1" || s.Vsync === 1) vt.classList.add("active");
          else vt.classList.remove("active");
        }
      }

      if (s.MaxFPS !== undefined) {
        var el = document.getElementById("settingsFpsLimit");
        if (el) el.value = s.MaxFPS;
      }
      if (s.FOV !== undefined) {
        var el = document.getElementById("settingsFov");
        if (el) el.value = s.FOV;
      }
      if (s.DrawFPS !== undefined) {
        setSetting("drawFps", s.DrawFPS === "1" || s.DrawFPS === 1);
        var dt = document.getElementById("settingsDrawFps");
        if (dt) {
          if (s.DrawFPS === "1" || s.DrawFPS === 1) dt.classList.add("active");
          else dt.classList.remove("active");
        }
      }
      if (s.SmoothFramerate !== undefined) {
        setSetting(
          "smoothFramerate",
          s.SmoothFramerate === "1" || s.SmoothFramerate === 1
        );
        var sf = document.getElementById("settingsSmoothFramerate");
        if (sf) {
          if (s.SmoothFramerate === "1" || s.SmoothFramerate === 1)
            sf.classList.add("active");
          else sf.classList.remove("active");
        }
      }

      if (s.RestrictGraphicsOptions !== undefined) {
        var unlocked =
          s.RestrictGraphicsOptions === "0" || s.RestrictGraphicsOptions === 0;
        setSetting("unlockGfx", unlocked);
        var ut = document.getElementById("settingsUnlockGfx");
        if (ut) {
          if (unlocked) ut.classList.add("active");
          else ut.classList.remove("active");
        }
      }
      if (s.MaxFrameLatency !== undefined) {
        var el = document.getElementById("settingsMaxLatency");
        if (el) el.value = s.MaxFrameLatency;
      }
      if (s.VideoMemory !== undefined) {
        var fv =
          (s.VideoMemory === "1" || s.VideoMemory === 1) &&
          (s.StreamMinResident === "0" || s.StreamMinResident === 0);
        setSetting("fullVram", fv);
        var ft = document.getElementById("settingsFullVram");
        if (ft) {
          if (fv) ft.classList.add("active");
          else ft.classList.remove("active");
        }
      }

      if (s.networkpassword !== undefined && networkPwInput)
        networkPwInput.value = s.networkpassword;
      if (s.netpassword !== undefined && netPasswordInput)
        netPasswordInput.value = s.netpassword;
      if (s.friendsOnly !== undefined) {
        var fo =
          s.friendsOnly === "1" ||
          s.friendsOnly === 1 ||
          s.friendsOnly === true;
        setSetting("friendsOnly", fo);
        var ft2 = document.getElementById("settingsFriendsOnly");
        if (ft2) {
          if (fo) ft2.classList.add("active");
          else ft2.classList.remove("active");
        }
      }

      if (s.reduceStutter !== undefined) {
        setSetting(
          "reduceStutter",
          s.reduceStutter === true || s.reduceStutter === "1"
        );
        var rst = document.getElementById("settingsReduceStutter");
        if (rst) {
          if (s.reduceStutter === true || s.reduceStutter === "1")
            rst.classList.add("active");
          else rst.classList.remove("active");
        }
      }
      applyGameDvars(s);

      if (s.assetLimits !== undefined) {
        var al =
          s.assetLimits === "1" ||
          s.assetLimits === 1 ||
          s.assetLimits === true;
        setSetting("assetLimits", al);
        var alt = document.getElementById("settingsAssetLimits");
        if (alt) {
          if (al) alt.classList.add("active");
          else alt.classList.remove("active");
        }
      }

      if (s.disable_asset_pools !== undefined) {
        var dap =
          s.disable_asset_pools === "1" ||
          s.disable_asset_pools === 1 ||
          s.disable_asset_pools === true;
        setSetting("disableAssetPools", dap);
        var dapt = document.getElementById("settingsDisableAssetPools");
        if (dapt) {
          if (dap) dapt.classList.add("active");
          else dapt.classList.remove("active");
        }
        var fieldset = document.getElementById("assetPoolsFieldset");
        if (fieldset) {
          if (dap) fieldset.classList.add("disabled");
          else fieldset.classList.remove("disabled");
        }
      }

      for (var poolKey in ASSET_POOL_DEFAULTS) {
        if (s[poolKey] !== undefined) {
          var poolInputs = document.querySelectorAll(
            '.asset-pool-input[data-pool="' + poolKey + '"]'
          );
          for (var pii = 0; pii < poolInputs.length; pii++) {
            poolInputs[pii].value = s[poolKey];
          }
        }
      }

      if (s.workshop_retry_attempts !== undefined) {
        var wri = document.getElementById("settingsWorkshopRetry");
        if (wri) wri.value = s.workshop_retry_attempts;
      }
      if (s.workshop_timeout !== undefined) {
        var wti = document.getElementById("settingsWorkshopTimeout");
        if (wti) wti.value = s.workshop_timeout;
      }
    } catch (e) {}
  }

  loadGameSettings();

  var resetBtn = document.getElementById("settingsResetBtn");
  if (resetBtn) {
    resetBtn.onclick = function () {
      showConfirm(
        "Reset Settings",
        "Are you sure you want to reset all settings to defaults? This cannot be undone.",
        function () {
          try {
            var ex = getExternal();
            // Revert file-backed toggles
            if (ex) {
              if (ex.toggleReduceStutter) ex.toggleReduceStutter("0");
              if (ex.setGameSetting) {
                ex.setGameSetting("asset_limits_enabled", "1");
                ex.setGameSetting("disable_asset_pools", "0");
                ex.setGameSetting("friendsOnly", "0");
                ex.setGameSetting("networkpassword", "");
                ex.setGameSetting("netpassword", "");
                ex.setGameSetting("workshop_retry_attempts", "30");
                ex.setGameSetting("workshop_timeout", "300");
                ex.setGameSetting(SETTING_DVARS.skipIntro, "0");
                ex.setGameSetting(SETTING_DVARS.skipAllIntros, "0");
                ex.setGameSetting("boiii_textPalette", "1");
                ex.setGameSetting(SETTING_DVARS.xpBar, "0");
                // Reset all pool sizes to defaults
                for (var pk in ASSET_POOL_DEFAULTS) {
                  ex.setGameSetting(pk, String(ASSET_POOL_DEFAULTS[pk]));
                }
              }
            }
          } catch (e) {}
          try {
            localStorage.removeItem("boiii_settings");
          } catch (e) {}
          for (var k in SETTINGS_DEFAULTS) {
            setSetting(k, SETTINGS_DEFAULTS[k]);
          }
          applySettingsToUI();
          if (networkPwInput) networkPwInput.value = "";
          if (netPasswordInput) netPasswordInput.value = "";
          loadGameSettings();
          showMessage(
            "Settings Reset",
            "All settings have been reset to defaults. Restart the game for changes to take effect."
          );
        }
      );
    };
  }

  var assetPoolsResetBtn = document.getElementById("assetPoolsResetBtn");
  if (assetPoolsResetBtn) {
    assetPoolsResetBtn.onclick = function () {
      showConfirm(
        "Reset Asset Pools",
        "Reset all asset pool sizes to their default values?",
        function () {
          try {
            var ex = getExternal();
            var inputs = document.querySelectorAll(".asset-pool-input");
            for (var ri = 0; ri < inputs.length; ri++) {
              var poolKey = inputs[ri].getAttribute("data-pool");
              var defVal = ASSET_POOL_DEFAULTS[poolKey];
              if (defVal !== undefined) {
                inputs[ri].value = defVal;
                if (ex && ex.setGameSetting)
                  ex.setGameSetting(poolKey, String(defVal));
              }
            }
          } catch (e) {}
          showMessage(
            "Asset Pools Reset",
            "All asset pool sizes have been reset to defaults. Restart the game for changes to take effect."
          );
        }
      );
    };
  }

  var workshopProgressFolder = document.getElementById(
    "workshopProgressFolder"
  );
  if (workshopProgressFolder) {
    workshopProgressFolder.onclick = function () {
      if (_workshopDownloadFolder && _workshopDownloadFolder.length > 0) {
        try {
          getExternal().openUrl(_workshopDownloadFolder);
        } catch (e) {}
      }
    };
  }

  refreshModsGrid();

  var _friendsData = [];
  var _friendPresence = {};
  var _friendAvatars = {};
  var _selfAvatar = "";
  var _friendRequests = { incoming: [], outgoing: [] };
  var _friendsTab = "friends";
  var _recentPlayers = [];
  var _friendJobQueue = [];
  var _friendJobRunning = false;
  var _steamInfo = { enabled: false, state: "disabled", name: "" };

  var DEFAULT_AVATARS = [
    "battery",
    "blackjack",
    "firebreak",
    "nomad",
    "outrider",
    "prophet",
    "reaper",
    "ruin",
    "seraph",
    "spectre",
  ];

  var COPY_ICON =
    '<svg viewBox="0 0 24 24"><rect x="9" y="9" width="11" height="11" rx="2" /><path d="M5 15V6a2 2 0 0 1 2-2h9" /></svg>';
  var friendsSearchInput = document.getElementById("friendsSearchInput");

  function defaultAvatar(id) {
    var text = String(id || "0");
    var hash = 0;
    for (var i = 0; i < text.length; i++) {
      hash = (hash * 31 + text.charCodeAt(i)) % 2147483647;
    }
    return "avatars/" + DEFAULT_AVATARS[hash % DEFAULT_AVATARS.length] + ".jpg";
  }

  function avatarHtml(id, url) {
    var src = url || defaultAvatar(id);
    return (
      '<div class="friend-avatar has-image"><img src="' +
      escapeHtml(src) +
      '" alt="" data-fallback="' +
      escapeHtml(defaultAvatar(id)) +
      '" /></div>'
    );
  }

  function wireAvatarFallbacks(root) {
    var images = root.querySelectorAll("img[data-fallback]");
    for (var i = 0; i < images.length; i++) {
      images[i].onerror = function () {
        var fallback = this.getAttribute("data-fallback");
        if (fallback && this.getAttribute("src") !== fallback) {
          this.setAttribute("src", fallback);
        }
      };
    }
  }

  function copyText(text, message) {
    try {
      if (window.clipboardData) window.clipboardData.setData("Text", text);
      else if (navigator.clipboard) navigator.clipboard.writeText(text);
      showToast(message);
    } catch (e) {}
  }

  function readPlayerNameSafe() {
    try {
      var ex = getExternal();
      if (ex && ex.readPlayerName) return ex.readPlayerName() || "";
    } catch (e) {}
    return "";
  }

  function loadFriendIdentity() {
    try {
      var ex = getExternal();
      if (!ex || !ex.readFriendIdentity) return;
      var identity = JSON.parse(ex.readFriendIdentity() || "{}");
      var code = identity.friend_code ? String(identity.friend_code) : "";
      var nameEl = document.getElementById("friendIdentityName");
      var codeEl = document.getElementById("friendIdentityCode");
      var copyBtn = document.getElementById("friendCodeCopyBtn");
      var avatarEl = document.getElementById("friendIdentityAvatar");
      var steamEl = document.getElementById("friendIdentitySteam");
      if (nameEl)
        nameEl.textContent = readPlayerNameSafe() || "Your BOIII identity";
      if (avatarEl) {
        avatarEl.className = "friend-avatar friend-avatar-lg has-image";
        avatarEl.innerHTML =
          '<img src="' +
          escapeHtml(_selfAvatar || defaultAvatar(code)) +
          '" alt="" data-fallback="' +
          escapeHtml(defaultAvatar(code)) +
          '" />';
        wireAvatarFallbacks(avatarEl);
      }
      if (steamEl) {
        steamEl.hidden = !(_steamInfo.enabled && _steamInfo.name);
        steamEl.textContent = _steamInfo.name
          ? "Steam: " + _steamInfo.name
          : "";
      }
      if (codeEl) codeEl.textContent = code || "Unavailable";
      if (copyBtn) {
        copyBtn.disabled = !code;
        copyBtn.setAttribute("data-code", code);
      }
    } catch (e) {}
  }

  function loadFriendsList() {
    try {
      var ex = getExternal();
      if (ex && ex.readFriends) {
        var raw = ex.readFriends();
        if (raw && typeof raw === "string" && raw.length > 0) {
          _friendsData = JSON.parse(raw);
          if (!Array.isArray(_friendsData)) _friendsData = [];
          var ownCode = "";
          try {
            ownCode = String(
              JSON.parse(ex.readFriendIdentity() || "{}").friend_code || ""
            );
          } catch (e) {}
          if (ownCode) {
            var others = [];
            for (var i = 0; i < _friendsData.length; i++)
              if (String(_friendsData[i].steam_id) !== ownCode)
                others.push(_friendsData[i]);
            _friendsData = others;
          }
        } else {
          _friendsData = [];
        }
      }
    } catch (e) {
      _friendsData = [];
    }
    renderFriendsList();
  }

  function presenceOf(sid) {
    var pres = _friendPresence[sid] || {};
    var state = pres.state || "offline";
    return {
      state: state,
      secret: pres.secret || "",
      text:
        state === "joinable"
          ? "In a party you can join"
          : state === "online"
            ? "Online"
            : "Offline",
    };
  }

  function friendItemHtml(f) {
    var sid = f.steam_id !== undefined ? String(f.steam_id) : "";
    var nm = f.name || "Unknown";
    var pres = presenceOf(sid);
    return (
      '<div class="friend-item is-' +
      pres.state +
      '" data-steamid="' +
      escapeHtml(sid) +
      '"><div class="friend-avatar-wrap">' +
      avatarHtml(sid, _friendAvatars[sid]) +
      '<span class="friend-presence-dot is-' +
      pres.state +
      '"></span></div><div class="friend-info"><div class="friend-name">' +
      escapeHtml(nm) +
      '</div><div class="friend-steamid friend-status-text is-' +
      pres.state +
      '">' +
      escapeHtml(pres.text) +
      "</div></div>" +
      (pres.state === "joinable" && pres.secret
        ? '<button type="button" class="btn btn-primary btn-sm friend-join-btn" data-secret="' +
          escapeHtml(pres.secret) +
          '" data-name="' +
          escapeHtml(nm) +
          '">Join</button>'
        : "") +
      '<button type="button" class="btn btn-icon btn-sm friend-copy-btn" data-copy-sid="' +
      escapeHtml(sid) +
      '" title="Copy friend code">' +
      COPY_ICON +
      '</button><button type="button" class="btn btn-icon btn-sm btn-remove friend-remove-btn" data-remove-sid="' +
      escapeHtml(sid) +
      '" data-remove-name="' +
      escapeHtml(nm) +
      '" title="Remove friend">' +
      TRASH_ICON +
      "</button></div>"
    );
  }

  function loadRecentPlayers() {
    var ex = getExternal();
    try {
      _recentPlayers =
        ex && ex.readRecentPlayers
          ? JSON.parse(ex.readRecentPlayers() || "[]")
          : [];
    } catch (e) {
      _recentPlayers = [];
    }
    if (!Array.isArray(_recentPlayers)) _recentPlayers = [];
    var recentCount = document.getElementById("recentCount");
    if (recentCount) recentCount.textContent = String(_recentPlayers.length);
  }

  function timeAgo(seconds) {
    var minutes = Math.max(
      0,
      Math.floor((new Date().getTime() / 1000 - seconds) / 60)
    );
    if (minutes < 1) return "just now";
    if (minutes < 60) return minutes + "m ago";
    if (minutes < 1440) return Math.floor(minutes / 60) + "h ago";
    return Math.floor(minutes / 1440) + "d ago";
  }

  function requestStateOf(sid) {
    for (var i = 0; i < _friendRequests.incoming.length; i++)
      if (String(_friendRequests.incoming[i].id) === sid) return "incoming";
    for (var o = 0; o < _friendRequests.outgoing.length; o++)
      if (String(_friendRequests.outgoing[o].id) === sid) return "outgoing";
    return "";
  }

  function isFriendCode(sid) {
    for (var i = 0; i < _friendsData.length; i++)
      if (String(_friendsData[i].steam_id) === sid) return true;
    return false;
  }

  function renderRecentList(list, query) {
    var onlineEl = document.getElementById("friendsOnlineCount");
    if (onlineEl) onlineEl.textContent = "";
    if (_recentPlayers.length === 0) {
      list.innerHTML =
        '<div class="friends-empty"><div class="friends-empty-text">No recent players</div><div class="friends-empty-sub">Players you meet in matches show up here.</div></div>';
      return;
    }

    var html = "";
    for (var i = 0; i < _recentPlayers.length; i++) {
      var p = _recentPlayers[i];
      var sid = String(p.steam_id);
      var nm = p.name || "Unknown";
      if (
        query &&
        nm.toLowerCase().indexOf(query) === -1 &&
        sid.indexOf(query) === -1
      )
        continue;
      var state = presenceOf(sid).state === "offline" ? "offline" : "online";
      var request = requestStateOf(sid);
      var action;
      if (isFriendCode(sid)) action = '<span class="recent-tag">Friend</span>';
      else if (request === "outgoing")
        action = '<span class="recent-tag">Requested</span>';
      else if (request === "incoming")
        action =
          '<button type="button" class="btn btn-primary btn-sm recent-action-btn" data-action="accept" data-id="' +
          escapeHtml(sid) +
          '">Accept</button>';
      else
        action =
          '<button type="button" class="btn btn-sm recent-action-btn" data-action="send" data-id="' +
          escapeHtml(sid) +
          '">Add friend</button>';
      html +=
        '<div class="friend-item is-' +
        state +
        '"><div class="friend-avatar-wrap">' +
        avatarHtml(sid, _friendAvatars[sid]) +
        '<span class="friend-presence-dot is-' +
        state +
        '"></span></div><div class="friend-info"><div class="friend-name">' +
        escapeHtml(nm) +
        '</div><div class="friend-steamid friend-status-text is-' +
        state +
        '">' +
        (state === "online" ? "Online &middot; " : "") +
        "Played " +
        escapeHtml(timeAgo(p.last_seen || 0)) +
        "</div></div>" +
        action +
        '<button type="button" class="btn btn-icon btn-sm friend-copy-btn" data-copy-sid="' +
        escapeHtml(sid) +
        '" title="Copy friend code">' +
        COPY_ICON +
        "</button></div>";
    }

    list.innerHTML =
      html ||
      '<div class="friends-empty"><div class="friends-empty-text">No matches</div><div class="friends-empty-sub">No recent player matches that search.</div></div>';
    wireAvatarFallbacks(list);

    var copyBtns = list.querySelectorAll(".friend-copy-btn");
    for (var ci = 0; ci < copyBtns.length; ci++) {
      copyBtns[ci].onclick = function () {
        copyText(
          this.getAttribute("data-copy-sid") || "",
          "Friend code copied"
        );
      };
    }

    var actionBtns = list.querySelectorAll(".recent-action-btn");
    for (var ai = 0; ai < actionBtns.length; ai++) {
      actionBtns[ai].onclick = function () {
        var action = this.getAttribute("data-action");
        this.disabled = true;
        startFriendJob(action, this.getAttribute("data-id"), function (last) {
          if (last.status === "ok" && action === "send")
            showToast("Friend request sent");
          else if (
            last.status === "accepted" ||
            (last.status === "ok" && action === "accept")
          )
            showToast("You're now friends");
          else if (last.status === "")
            showMessage(
              "Friends",
              "Couldn't reach the master server. Try again later."
            );
          else if (last.status !== "ok")
            showMessage(
              "Friends",
              FRIEND_RESULT_MESSAGES[last.status] ||
                "Something went wrong. Try again."
            );
        });
      };
    }
  }

  function renderFriendsList() {
    var list = document.getElementById("friendsList");
    var countEl = document.getElementById("friendsCount");
    var onlineEl = document.getElementById("friendsOnlineCount");
    if (!list) return;
    if (countEl) countEl.textContent = String(_friendsData.length);

    if (_friendsTab === "recent") {
      renderRecentList(
        list,
        friendsSearchInput
          ? friendsSearchInput.value.replace(/^\s+|\s+$/g, "").toLowerCase()
          : ""
      );
      return;
    }

    if (_friendsData.length === 0) {
      if (onlineEl) onlineEl.textContent = "";
      list.innerHTML =
        '<div class="friends-empty"><div class="friends-empty-icon"><svg viewBox="0 0 24 24"><circle cx="9" cy="8" r="3.5" /><path d="M3 19c.8-3.2 3.2-5 6-5s5.2 1.8 6 5M16 11h6M19 8v6" /></svg></div><div class="friends-empty-text">No friends yet</div><div class="friends-empty-sub">Send a request with a friend code or a player name.</div></div>';
      return;
    }

    var query = friendsSearchInput
      ? friendsSearchInput.value.replace(/^\s+|\s+$/g, "").toLowerCase()
      : "";
    var groups = { joinable: [], online: [], offline: [] };
    var onlineCount = 0;
    for (var i = 0; i < _friendsData.length; i++) {
      var f = _friendsData[i];
      var sid = f.steam_id !== undefined ? String(f.steam_id) : "";
      var state = presenceOf(sid).state;
      if (state !== "offline") onlineCount++;
      var nm = f.name || "Unknown";
      if (
        query &&
        nm.toLowerCase().indexOf(query) === -1 &&
        sid.indexOf(query) === -1
      )
        continue;
      groups[state].push(f);
    }
    if (onlineEl)
      onlineEl.textContent = onlineCount > 0 ? onlineCount + " online" : "";

    var sections = [
      ["joinable", "Joinable"],
      ["online", "Online"],
      ["offline", "Offline"],
    ];
    var html = "";
    for (var s = 0; s < sections.length; s++) {
      var entries = groups[sections[s][0]];
      if (entries.length === 0) continue;
      entries.sort(function (a, b) {
        return String(a.name || "").toLowerCase() <
          String(b.name || "").toLowerCase()
          ? -1
          : 1;
      });
      html +=
        '<div class="friends-section-title">' +
        sections[s][1] +
        " &middot; " +
        entries.length +
        "</div>";
      for (var e = 0; e < entries.length; e++)
        html += friendItemHtml(entries[e]);
    }

    list.innerHTML =
      html ||
      '<div class="friends-empty"><div class="friends-empty-text">No matches</div><div class="friends-empty-sub">No friend matches that search.</div></div>';
    wireAvatarFallbacks(list);

    var joinBtns = list.querySelectorAll(".friend-join-btn");
    for (var ji = 0; ji < joinBtns.length; ji++) {
      joinBtns[ji].onclick = function () {
        var secret = this.getAttribute("data-secret") || "";
        var who = this.getAttribute("data-name") || "your friend";
        showConfirm(
          "Join " + escapeHtml(who),
          "Start the game and join <strong>" +
            escapeHtml(who) +
            "</strong>'s party?",
          function () {
            var ex = getExternal();
            if (
              !ex ||
              !ex.setPendingJoin ||
              ex.setPendingJoin(secret) !== "ok"
            ) {
              showMessage("Join", "Couldn't join this party.");
              return;
            }
            document.getElementById("playBtn").click();
          },
          "Join"
        );
      };
    }

    var copyBtns = list.querySelectorAll(".friend-copy-btn");
    for (var ci = 0; ci < copyBtns.length; ci++) {
      copyBtns[ci].onclick = function () {
        copyText(
          this.getAttribute("data-copy-sid") || "",
          "Friend code copied"
        );
      };
    }

    var removeBtns = list.querySelectorAll(".friend-remove-btn");
    for (var ri = 0; ri < removeBtns.length; ri++) {
      (function (btn) {
        btn.onclick = function () {
          var sid = btn.getAttribute("data-remove-sid");
          if (!sid) return;
          showConfirm(
            "Remove friend",
            "Remove <strong>" +
              escapeHtml(btn.getAttribute("data-remove-name") || sid) +
              "</strong> from your friends? You'll also be removed from their list.",
            function () {
              try {
                var ex = getExternal();
                if (ex && ex.removeFriend) ex.removeFriend(sid);
              } catch (e) {}
              _friendsData = _friendsData.filter(function (f) {
                return String(f.steam_id) !== sid;
              });
              renderFriendsList();
              startFriendJob("remove", sid);
            },
            "Remove"
          );
        };
      })(removeBtns[ri]);
    }
  }

  if (friendsSearchInput) friendsSearchInput.oninput = renderFriendsList;

  var FRIEND_RESULT_MESSAGES = {
    exists: "You already sent this player a friend request.",
    self: "That's your own friend code.",
    limit: "Too many pending friend requests. Try again later.",
    missing: "That friend request is no longer available.",
    expired: "The master server didn't accept the request in time. Try again.",
    invalid: "The master server rejected the request.",
    badkey:
      "Your identity key couldn't be used to sign the request. Restart the launcher. If it keeps happening, make sure your antivirus isn't blocking %LOCALAPPDATA%\\boiii\\user.",
    badsig:
      "The master server couldn't verify your identity. Restart the launcher. If it keeps happening, make sure your antivirus isn't blocking %LOCALAPPDATA%\\boiii\\user.",
    badid:
      "That friend code isn't valid. Copy it again and make sure no digits are missing.",
    notfound:
      "No online player has that name. They need the launcher or game open, or you can use their friend code.",
    ambiguous:
      "More than one online player has that name. Use their friend code instead.",
  };

  function startFriendJob(action, target, done) {
    _friendJobQueue.push({ action: action, target: target, done: done });
    runNextFriendJob();
  }

  function runNextFriendJob() {
    if (_friendJobRunning || _friendJobQueue.length === 0) return;
    var ex = getExternal();
    if (!ex || !ex.friendRequestsStart) {
      _friendJobQueue = [];
      return;
    }
    var job = _friendJobQueue.shift();
    var started = "";
    try {
      started = ex.friendRequestsStart(
        job.action,
        job.target ? String(job.target) : "0"
      );
    } catch (e) {}
    if (started === "busy") {
      _friendJobQueue.unshift(job);
      setTimeout(runNextFriendJob, 500);
      return;
    }
    if (started !== "ok") {
      if (job.done) job.done({ status: "invalid" });
      runNextFriendJob();
      return;
    }
    _friendJobRunning = true;
    pollFriendJob(job);
  }

  function pollFriendJob(job) {
    setTimeout(function () {
      var state = {};
      try {
        state = JSON.parse(getExternal().friendRequestsState() || "{}");
      } catch (e) {}
      if (state.busy) {
        pollFriendJob(job);
        return;
      }
      _friendJobRunning = false;
      applyFriendState(state);
      if (job.done) job.done(state.last || {});
      runNextFriendJob();
    }, 400);
  }

  function applyFriendState(state) {
    if (state.ok) {
      _friendRequests.incoming = state.incoming || [];
      _friendRequests.outgoing = state.outgoing || [];
    }
    if (state.presence) _friendPresence = state.presence;
    if (state.avatars) _friendAvatars = state.avatars;
    if (
      typeof state.selfAvatar === "string" &&
      state.selfAvatar !== _selfAvatar
    ) {
      _selfAvatar = state.selfAvatar;
      loadFriendIdentity();
    }
    if (state.changed) loadFriendsList();
    else renderFriendsList();
    renderFriendRequests();
  }

  function syncFriendRequests() {
    if (_friendJobRunning || _friendJobQueue.length > 0) return;
    startFriendJob("sync", "0");
  }

  function renderFriendRequests() {
    var list = document.getElementById("friendRequestsList");
    var countEl = document.getElementById("friendRequestsCount");
    var badge = document.getElementById("friendRequestsBadge");
    var incoming = _friendRequests.incoming;
    var outgoing = _friendRequests.outgoing;

    if (countEl) countEl.textContent = String(incoming.length);
    if (badge) {
      badge.textContent = incoming.length > 9 ? "9+" : String(incoming.length);
      badge.className = "nav-badge" + (incoming.length > 0 ? " visible" : "");
    }
    if (!list) return;

    if (incoming.length === 0 && outgoing.length === 0) {
      list.innerHTML =
        '<div class="friend-request-empty">No pending friend requests.</div>';
      return;
    }

    var html = "";
    for (var i = 0; i < incoming.length; i++) {
      var inc = incoming[i];
      html +=
        '<div class="friend-request-item">' +
        avatarHtml(inc.id, _friendAvatars[inc.id]) +
        '<div class="friend-info"><div class="friend-name">' +
        escapeHtml(inc.name || "Unknown") +
        '</div><div class="friend-steamid">Wants to add you</div></div>' +
        '<button type="button" class="btn btn-primary btn-sm friend-request-btn" data-action="accept" data-id="' +
        escapeHtml(inc.id) +
        '">Accept</button><button type="button" class="btn btn-sm friend-request-btn" data-action="decline" data-id="' +
        escapeHtml(inc.id) +
        '">Decline</button></div>';
    }
    for (var o = 0; o < outgoing.length; o++) {
      var out = outgoing[o];
      html +=
        '<div class="friend-request-item">' +
        avatarHtml(out.id, _friendAvatars[out.id]) +
        '<div class="friend-info"><div class="friend-name">' +
        escapeHtml(out.name || out.id) +
        '</div><div class="friend-steamid">Request sent</div></div>' +
        '<button type="button" class="btn btn-sm friend-request-btn" data-action="cancel" data-id="' +
        escapeHtml(out.id) +
        '">Cancel</button></div>';
    }
    list.innerHTML = html;
    wireAvatarFallbacks(list);

    var buttons = list.querySelectorAll(".friend-request-btn");
    for (var b = 0; b < buttons.length; b++) {
      buttons[b].onclick = function () {
        var action = this.getAttribute("data-action");
        var id = this.getAttribute("data-id");
        this.disabled = true;
        startFriendJob(action, id, function (last) {
          if (last.status === "") {
            showMessage(
              "Friends",
              "Couldn't reach the master server. Try again later."
            );
          } else if (action === "accept" && last.status === "ok") {
            showToast("Friend added");
          } else if (last.status && last.status !== "ok") {
            showMessage(
              "Friends",
              FRIEND_RESULT_MESSAGES[last.status] ||
                "Something went wrong. Try again."
            );
          }
        });
      };
    }
  }

  var friendAddBtn = document.getElementById("friendAddBtn");
  if (friendAddBtn) {
    friendAddBtn.onclick = function () {
      var sidInput = document.getElementById("friendCodeInput");
      if (!sidInput) return;

      var sid = sidInput.value.replace(/^\s+|\s+$/g, "");
      if (!sid) {
        showMessage("Add Friend", "Enter a friend code or a player name.");
        return;
      }
      var byCode = /^\d{5,20}$/.test(sid);
      for (var i = 0; i < _friendsData.length; i++) {
        var known = _friendsData[i];
        if (
          (byCode && String(known.steam_id) === sid) ||
          (!byCode &&
            String(known.name || "").toLowerCase() === sid.toLowerCase())
        ) {
          showMessage("Add Friend", "This player is already your friend.");
          return;
        }
      }

      friendAddBtn.disabled = true;
      startFriendJob(byCode ? "send" : "sendname", sid, function (last) {
        friendAddBtn.disabled = false;
        if (last.status === "ok") {
          sidInput.value = "";
          showToast("Friend request sent");
        } else if (last.status === "accepted") {
          sidInput.value = "";
          showToast("You're now friends");
        } else if (last.status === "") {
          showMessage(
            "Add Friend",
            "Couldn't reach the master server. Try again later."
          );
        } else {
          showMessage(
            "Add Friend",
            FRIEND_RESULT_MESSAGES[last.status] ||
              "Couldn't send the friend request."
          );
        }
      });
    };
    var fc = document.getElementById("friendCodeInput");
    if (fc)
      fc.onkeydown = function (e) {
        if ((e.keyCode || e.which) === 13) friendAddBtn.click();
      };
  }

  var STEAM_STATUS_TEXT = {
    synced: "Your friend code follows your Steam account to any PC.",
    empty: "Your identity gets saved to Steam Cloud when you start the game.",
    different:
      "Your Steam account has another identity saved. You can switch to it in Settings.",
    no_steam: "Steam isn't running right now.",
    not_owned: "Black Ops III isn't on this Steam account.",
  };

  function loadSteamIdentity() {
    var ex = getExternal();
    var homeBtn = document.getElementById("homeSteamBtn");
    if (!ex || !ex.getSteamIdentity) {
      if (homeBtn) homeBtn.hidden = true;
      return;
    }
    try {
      _steamInfo = JSON.parse(ex.getSteamIdentity() || "{}");
    } catch (e) {
      _steamInfo = { enabled: false, state: "disabled", name: "" };
    }
    if (homeBtn) {
      homeBtn.hidden = false;
      homeBtn.className =
        "btn btn-steam" + (_steamInfo.enabled ? " is-connected" : "");
      homeBtn.title = _steamInfo.enabled
        ? (STEAM_STATUS_TEXT[_steamInfo.state] || "Steam connected") +
          " Click to disconnect."
        : "Use the same friend code on every PC, and join friends from Steam.";
    }
    var homeText = document.getElementById("homeSteamText");
    if (homeText)
      homeText.textContent = _steamInfo.enabled
        ? _steamInfo.name || "Steam"
        : "Connect Steam";
    renderIdentitySetting();
    loadFriendIdentity();
  }

  function switchIdentity(action, done) {
    var ex = getExternal();
    var ok =
      ex && ex.steamIdentityAction && ex.steamIdentityAction(action) === "ok";
    _selfAvatar = "";
    loadSteamIdentity();
    loadFriendsList();
    syncFriendRequests();
    if (ok)
      showToast(
        action === "use"
          ? "Now using your Steam identity"
          : "Now using this PC's identity"
      );
    else showMessage("Identity", "Couldn't switch identity. Try again.");
    if (done) done(ok);
  }

  function renderIdentitySetting() {
    var section = document.getElementById("settingsIdentitySection");
    if (!section) return;
    var label = document.getElementById("settingsIdentityLabel");
    var desc = document.getElementById("settingsIdentityDesc");
    var btn = document.getElementById("settingsIdentityBtn");
    var mode = "";
    if (_steamInfo.enabled && _steamInfo.state === "different") mode = "use";
    else if (
      _steamInfo.enabled &&
      _steamInfo.state === "synced" &&
      _steamInfo.hasLocal
    )
      mode = "local";
    section.hidden = !mode;
    if (!mode) return;
    if (mode === "use") {
      label.textContent = "Using this PC's identity";
      desc.textContent =
        "Your Steam account has a different identity saved from another PC. Switching changes your friend code and your progress on servers.";
      btn.textContent = "Use Steam identity";
    } else {
      label.textContent = "Using your Steam identity";
      desc.textContent =
        "This PC's previous identity is still saved here. You can switch back to it any time.";
      btn.textContent = "Switch back";
    }
    btn.onclick = function () {
      showConfirm(
        "Switch identity",
        mode === "use"
          ? "Your friend code and server progress will change to the ones saved on your Steam account. This PC's identity stays saved, and you can switch back here."
          : "Your friend code and server progress will change back to this PC's identity. Your Steam identity stays on your Steam account.",
        function () {
          switchIdentity(mode);
        },
        "Switch"
      );
    };
  }

  function setSteamStep(name, state) {
    var step = document.querySelector('.steam-step[data-step="' + name + '"]');
    if (!step) return;
    step.className = "steam-step" + (state ? " is-" + state : "");
  }

  function openSteamPopup() {
    var popup = document.getElementById("steamPopup");
    if (!popup) return;
    var benefits = document.getElementById("steamBenefits");
    var steps = document.getElementById("steamSteps");
    var result = document.getElementById("steamResult");
    var connectBtn = document.getElementById("steamPopupConnect");
    var cancelBtn = document.getElementById("steamPopupCancel");
    var busy = false;

    benefits.hidden = false;
    steps.hidden = true;
    result.textContent = "";
    connectBtn.style.display = "";
    connectBtn.disabled = false;
    connectBtn.lastChild.textContent = "Connect Steam";
    cancelBtn.textContent = "Not now";
    setSteamStep("steam", "");
    setSteamStep("owner", "");
    setSteamStep("identity", "");
    popup.classList.add("active");

    function close() {
      if (busy) return;
      popup.classList.remove("active");
    }
    cancelBtn.onclick = close;
    document.getElementById("steamPopupClose").onclick = close;
    popup.onclick = function (e) {
      if (e.target === popup) close();
    };

    function finish(message) {
      busy = false;
      result.textContent = message;
      cancelBtn.textContent = "Close";
      loadSteamIdentity();
      syncFriendRequests();
    }

    connectBtn.onclick = function () {
      if (busy) return;
      busy = true;
      connectBtn.disabled = true;
      benefits.hidden = true;
      steps.hidden = false;
      setSteamStep("steam", "active");

      var deadline = Date.now() + 90000;
      var waited = false;
      var attempt = function () {
        var response = {};
        try {
          response = JSON.parse(getExternal().steamConnect() || "{}");
        } catch (e) {
          response = { status: "no_steam" };
        }

        var waiting = {
          starting: "Starting Steam...",
          signed_out:
            "Waiting for Steam to be ready. Sign in if it asks you to...",
        };
        if (
          waiting[response.status] ||
          (waited && response.status === "no_steam")
        ) {
          if (Date.now() < deadline) {
            waited = true;
            result.textContent =
              waiting[response.status] || "Connecting to Steam...";
            setTimeout(attempt, 2000);
            return;
          }
        }

        var failures = {
          not_installed:
            "Steam isn't installed on this PC. Install Steam, then try again.",
          starting:
            "Steam didn't finish starting. Open Steam, sign in, then try again.",
          signed_out:
            "Steam is open but the launcher couldn't connect to it. Make sure you're signed in, then try again.",
          elevated:
            "Steam is running as administrator, so the launcher can't talk to it. Restart Steam normally (not as administrator), then try again.",
          no_steam:
            "Couldn't connect to Steam. Make sure Steam is open and signed in, then try again.",
        };
        if (failures[response.status]) {
          setSteamStep("steam", "failed");
          connectBtn.disabled = false;
          finish(failures[response.status]);
          return;
        }
        result.textContent = "";

        setSteamStep("steam", "done");
        setSteamStep("owner", "active");
        setTimeout(function () {
          if (response.status === "not_owned") {
            setSteamStep("owner", "failed");
            finish(
              "Black Ops III isn't on this Steam account, so Steam features stay off. Everything else works as normal."
            );
            return;
          }

          setSteamStep("owner", "done");
          setSteamStep("identity", "active");
          setTimeout(function () {
            setSteamStep("identity", "done");
            connectBtn.style.display = "none";
            var who = response.name ? " as " + response.name : "";
            var messages = {
              synced:
                "Connected" +
                who +
                ". Your friend code already follows your Steam account.",
              uploaded:
                "Connected" +
                who +
                ". Your friend code is now saved to your Steam account.",
              switched:
                "Connected" +
                who +
                ". Switched to the identity saved on your Steam account. This PC's old one is backed up.",
              local:
                "Connected" +
                who +
                ". Steam Cloud isn't available for Black Ops III, so your friend code stays on this PC.",
            };
            if (response.identity === "different") {
              finish(
                "Connected" +
                  who +
                  ". Your Steam account already has an identity saved from another PC. Switch to it, or keep this PC's identity. Your progress on servers is tied to the identity you use. You can change this later in Settings."
              );
              cancelBtn.textContent = "Keep this PC's";
              connectBtn.style.display = "";
              connectBtn.disabled = false;
              connectBtn.lastChild.textContent = "Use Steam identity";
              connectBtn.onclick = function () {
                switchIdentity("use", function () {
                  popup.classList.remove("active");
                });
              };
              return;
            }
            finish(messages[response.identity] || "Connected" + who + ".");
          }, 600);
        }, 600);
      };
      setTimeout(attempt, 400);
    };
  }

  var homeSteamBtn = document.getElementById("homeSteamBtn");
  if (homeSteamBtn) {
    homeSteamBtn.onclick = function () {
      if (!_steamInfo || !_steamInfo.enabled) {
        openSteamPopup();
        return;
      }
      var state = _steamInfo.state;
      var usingSteam = state === "synced";
      var canLocal = usingSteam && _steamInfo.hasLocal;
      var canSteam = state === "different";
      var note = "";
      if (usingSteam && !canLocal)
        note = "This PC already uses the identity saved on your Steam account.";
      else if (canSteam)
        note =
          "Your Steam account has a different identity saved from another PC. Switching changes your friend code and server progress.";
      else if (!usingSteam)
        note =
          "No identity is saved on your Steam account yet, so this PC's identity is used.";
      var toggle =
        '<div class="identity-toggle-label">Identity in use</div>' +
        '<div class="identity-toggle">' +
        '<button type="button" class="btn btn-sm' +
        (usingSteam ? "" : " btn-primary") +
        '" data-identity="local"' +
        (!usingSteam || canLocal ? "" : " disabled") +
        ">This PC</button>" +
        '<button type="button" class="btn btn-sm' +
        (usingSteam ? " btn-primary" : "") +
        '" data-identity="use"' +
        (usingSteam || canSteam ? "" : " disabled") +
        ">Steam</button></div>" +
        (note
          ? '<div class="identity-toggle-note">' + escapeHtml(note) + "</div>"
          : "") +
        '<div class="identity-toggle-note">Disconnecting turns off Steam invites and your Steam picture. Your friend code stays the same on this PC.</div>';
      showConfirm(
        "Steam account" + (_steamInfo.name ? " · " + _steamInfo.name : ""),
        toggle,
        function () {
          var ex = getExternal();
          if (ex && ex.steamDisconnect) ex.steamDisconnect();
          _selfAvatar = "";
          loadSteamIdentity();
          syncFriendRequests();
        },
        "Disconnect"
      );
      var body = document.getElementById("confirmPopupBody");
      var buttons = body ? body.querySelectorAll("[data-identity]") : [];
      for (var i = 0; i < buttons.length; i++) {
        buttons[i].onclick = function () {
          if (this.disabled || this.className.indexOf("btn-primary") >= 0)
            return;
          var action = this.getAttribute("data-identity");
          document.getElementById("confirmPopup").classList.remove("active");
          showConfirm(
            "Switch identity",
            action === "use"
              ? "Your friend code and server progress will change to the ones saved on your Steam account. This PC's identity stays saved, and you can switch back."
              : "Your friend code and server progress will change back to this PC's identity. Your Steam identity stays on your Steam account.",
            function () {
              switchIdentity(action);
            },
            "Switch"
          );
        };
      }
    };
  }

  var friendCodeCopyBtn = document.getElementById("friendCodeCopyBtn");
  if (friendCodeCopyBtn) {
    friendCodeCopyBtn.onclick = function () {
      var code = friendCodeCopyBtn.getAttribute("data-code") || "";
      if (!code) return;
      copyText(code, "Friend code copied");
    };
  }

  var origSetPage = setPage;
  setPage = function (targetPage) {
    origSetPage(targetPage);
    if (targetPage === "settings") loadSteamIdentity();
    if (targetPage === "friends") {
      loadRecentPlayers();
      loadFriendsList();
      loadSteamIdentity();
      syncFriendRequests();
    }
  };

  var friendsTabs = document.querySelectorAll(".friends-tab");
  for (var ft = 0; ft < friendsTabs.length; ft++) {
    friendsTabs[ft].onclick = function () {
      _friendsTab = this.getAttribute("data-friends-tab");
      for (var t = 0; t < friendsTabs.length; t++)
        friendsTabs[t].className =
          "friends-tab" + (friendsTabs[t] === this ? " active" : "");
      if (friendsSearchInput)
        friendsSearchInput.placeholder =
          _friendsTab === "recent" ? "Search recent players" : "Search friends";
      if (_friendsTab === "recent") loadRecentPlayers();
      renderFriendsList();
    };
  }

  loadRecentPlayers();
  loadFriendsList();
  loadSteamIdentity();
  renderFriendRequests();
  setTimeout(syncFriendRequests, 1500);
  setInterval(function () {
    if (!document.hidden && activePage === "friends") syncFriendRequests();
  }, 20000);
  setInterval(function () {
    if (document.hidden || activePage !== "friends") syncFriendRequests();
  }, 60000);

  function versionTagFromStored(value) {
    if (!value) return value;
    var tag = value;
    if (tag.indexOf("boiii-") === 0) tag = tag.substring("boiii-".length);
    if (tag.slice(-4) === ".exe") tag = tag.slice(0, -4);
    return tag;
  }

  function selectVersion(value, label) {
    _selectedVersion = value;
    _versionLoaded = true;
    window.launcherSelectedVersion = value;
    if (window.onLauncherVersionChanged) window.onLauncherVersionChanged(value);
    if (verDropText) verDropText.textContent = label;
    if (versionOptions) {
      var opts = versionOptions.querySelectorAll(".version-selector-option");
      for (var i = 0; i < opts.length; i++) {
        if (opts[i].getAttribute("data-value") === value) {
          opts[i].className = "version-selector-option selected";
        } else {
          opts[i].className = "version-selector-option";
        }
      }
    }
    if (versionDropdown)
      versionDropdown.className = "version-selector-container";

    try {
      var ex = getExternal();
      if (ex && ex.setSelectedVersion) {
        ex.setSelectedVersion(value);
      }
    } catch (e) {}
  }

  var _loadedIsBeta = null;
  var _versionLoaded = false;

  function readStoredVersion() {
    try {
      var stored =
        getExternal() &&
        getExternal().getSelectedVersion &&
        getExternal().getSelectedVersion();
      if (stored) return versionTagFromStored(String(stored));
    } catch (e) {}
    return null;
  }

  function loadedIsBeta() {
    if (_loadedIsBeta === null) {
      var stored = readStoredVersion();
      if (stored) _loadedIsBeta = stored === "beta";
    }
    return _loadedIsBeta === true;
  }
  loadedIsBeta();

  function pickVersion(value, label) {
    selectVersion(value, label);
    if ((value === "beta") === loadedIsBeta()) return;
    try {
      var ex = getExternal();
      if (ex.launcherUiDiffers && String(ex.launcherUiDiffers()) === "0")
        return;
    } catch (e) {}
    showConfirm(
      "Restart launcher",
      (value === "beta"
        ? "The <strong>Beta</strong> has its own launcher and game files."
        : "<strong>" +
          escapeHtml(label) +
          "</strong> uses the release launcher and game files.") +
        " Restart the launcher now to load them?",
      function () {
        var result;
        try {
          result = String(getExternal().restartLauncher(value));
        } catch (e) {
          result = "error:" + (e && e.message ? e.message : e);
        }
        if (result.indexOf("error") === 0) {
          showMessage(
            "Restart failed",
            "The launcher couldn't restart itself (" +
              result.replace(/^error:?\s*/, "") +
              "). Close it and open boiii.exe again to load the selected version."
          );
        }
      },
      "Restart"
    );
  }

  function addVersionOption(value, label, prepend) {
    if (!versionOptions) return;
    var div = document.createElement("div");
    div.className = "version-selector-option";
    div.setAttribute("data-value", value);
    div.textContent = label;
    div.onclick = function () {
      pickVersion(value, label);
    };
    if (prepend && versionOptions.firstChild) {
      versionOptions.insertBefore(div, versionOptions.firstChild);
    } else {
      versionOptions.appendChild(div);
    }
  }

  if (verDropDisplay) {
    verDropDisplay.onclick = function () {
      if (!versionDropdown) return;
      if (versionDropdown.className.indexOf("open") !== -1) {
        versionDropdown.className = "version-selector-container";
      } else {
        versionDropdown.className = "version-selector-container open";
      }
    };
  }

  function getLatestLabel() {
    return _latestVersionTag
      ? _latestVersionTag + " (Latest)"
      : "Latest (Auto-update)";
  }

  if (versionOptions) {
    var defaultOpt = versionOptions.querySelector(".version-selector-option");
    if (defaultOpt) {
      defaultOpt.onclick = function () {
        pickVersion("latest", getLatestLabel());
      };
    }
  }

  document.addEventListener("click", function (e) {
    if (versionDropdown && versionDropdown.className.indexOf("open") !== -1) {
      var target = e.target || e.srcElement;
      var inside = false;
      while (target) {
        if (target === versionDropdown) {
          inside = true;
          break;
        }
        target = target.parentNode;
      }
      if (!inside) {
        versionDropdown.className = "version-selector-container";
      }
    }
  });

  try {
    var sv = readStoredVersion();
    if (sv) {
      _selectedVersion = sv;
      _versionLoaded = true;

      var initialLabel = getLatestLabel();
      if (_selectedVersion === "beta") initialLabel = "Beta (Experimental)";
      else if (_selectedVersion !== "latest") initialLabel = _selectedVersion;
      selectVersion(_selectedVersion, initialLabel);
    }
  } catch (e) {}

  function fetchReleases() {
    if (!versionOptions) return;

    var url = "https://api.github.com/repos/Ezz-lol/boiii-free/releases";
    var xhr = new XMLHttpRequest();
    xhr.open("GET", url, true);
    xhr.onreadystatechange = function () {
      if (xhr.readyState !== 4) return;

      if (xhr.status === 200) {
        try {
          var releases = JSON.parse(xhr.responseText);
          window.launcherReleases = releases;
          if (window.onLauncherReleases) window.onLauncherReleases(releases);
          if (releases && Array.isArray(releases) && releases.length) {
            _latestVersionTag = releases[0].tag_name;
            var defaultOptEl = versionOptions.querySelector(
              '.version-selector-option[data-value="latest"]'
            );
            if (defaultOptEl) {
              defaultOptEl.textContent = getLatestLabel();
            }
          }
          if (releases && Array.isArray(releases)) {
            for (var i = 0; i < releases.length; i++) {
              var rel = releases[i];
              var tagName = rel.tag_name;
              var assets = rel.assets || [];
              var boiiiAsset = null;
              for (var j = 0; j < assets.length; j++) {
                if (assets[j].name === "boiii.exe") {
                  boiiiAsset = assets[j];
                  break;
                }
              }
              if (boiiiAsset) {
                _versionsData[tagName] = {
                  url: boiiiAsset.browser_download_url,
                  name: "versions/boiii-" + tagName + ".exe",
                };
                // The newest release is already represented by the Latest
                // entry, so skip adding it a second time as its own row.
                if (tagName !== _latestVersionTag) {
                  addVersionOption(tagName, tagName);
                }
              }
            }
          }
          if (!_versionLoaded) {
            var storedNow = readStoredVersion();
            if (storedNow) {
              _selectedVersion = storedNow;
              _versionLoaded = true;
            }
          }
          if (!_versionLoaded) return;
          var label = getLatestLabel();
          if (_selectedVersion === "beta") label = "Beta (Experimental)";
          else if (_selectedVersion !== "latest") label = _selectedVersion;
          selectVersion(_selectedVersion, label);
        } catch (e) {
          if (window.launcherReleases === undefined) {
            window.launcherReleases = false;
            if (window.onLauncherReleases) window.onLauncherReleases(false);
          }
          console.error("Error parsing releases:", e);
        }
      } else {
        window.launcherReleases = false;
        if (window.onLauncherReleases) window.onLauncherReleases(false);
        console.error("Error fetching releases:", xhr.status, xhr.statusText);
      }
    };
    xhr.send();
  }

  // Beta build - added first and prepended so it stays pinned at the top
  // of the list regardless of when the releases fetch below resolves.
  _versionsData["beta"] = {
    url: "https://r2.ezz.lol/boiii/beta/boiii.exe",
    name: "versions/boiii-beta.exe",
  };
  var betaInvite = document.getElementById("betaInvite");
  if (betaInvite) {
    betaInvite.onclick = function () {
      betaInvite.hidden = true;
      pickVersion("beta", "Beta (Experimental)");
    };
  }

  function offerBeta() {
    if (
      versionOptions &&
      !versionOptions.querySelector('[data-value="beta"]')
    ) {
      addVersionOption("beta", "Beta (Experimental)", true);
    }
    if (betaInvite)
      betaInvite.hidden = loadedIsBeta() || _selectedVersion === "beta";
  }

  if (loadedIsBeta() || readStoredVersion() === "beta") {
    offerBeta();
  } else {
    var betaXhr = new XMLHttpRequest();
    betaXhr.open(
      "GET",
      "https://api.github.com/repos/Ezz-lol/boiii-free/compare/main...beta",
      true
    );
    betaXhr.onreadystatechange = function () {
      if (betaXhr.readyState !== 4) return;
      var ahead = 1;
      try {
        if (betaXhr.status === 200)
          ahead = JSON.parse(betaXhr.responseText).ahead_by;
      } catch (e) {}
      if (ahead > 0) offerBeta();
    };
    betaXhr.send();
  }

  fetchReleases();

  var creditsPopup = document.getElementById("creditsPopup");
  var versionDisplay = document.getElementById("versionDisplay");
  if (versionDisplay && creditsPopup) {
    var creditsBtn = document.getElementById("creditsBtn");
    if (creditsBtn) {
      creditsBtn.onclick = function () {
        creditsPopup.classList.add("active");
      };
    }
    var creditsClose = creditsPopup.querySelector(".popup-close");
    if (creditsClose) {
      creditsClose.onclick = function () {
        creditsPopup.classList.remove("active");
      };
    }
    creditsPopup.onclick = function (e) {
      if (e.target === creditsPopup) {
        creditsPopup.classList.remove("active");
      }
    };
  }
})();
