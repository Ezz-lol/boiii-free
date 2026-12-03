(function () {
  var REPO = "Ezz-lol/boiii-free";
  var CACHE_KEY = "recentContributorsCacheV2";
  var CACHE_MS = 6 * 60 * 60 * 1000;
  var MAX_SHOWN = 6;
  var MAX_PAGES = 3;
  var MAINTAINERS = {
    skwll: true,
    frozedy: true,
    xfrozedyx: true,
    amkillam: true,
    "level-checker": true,
  };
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

  var list = document.getElementById("contribList");
  var githubBtn = document.getElementById("contribGithubBtn");
  var versionDisplay = document.getElementById("versionDisplay");
  if (!list) return;

  var loaded = false;
  var loading = false;

  function escapeHtml(text) {
    return String(text)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;");
  }

  function openUrl(url) {
    try {
      window.getExternal().openUrl(url);
    } catch (e) {}
  }

  function formatDate(iso) {
    var m = /^(\d{4})-(\d{2})-(\d{2})/.exec(iso || "");
    if (!m) return "";
    return (
      MONTHS[parseInt(m[2], 10) - 1] + " " + parseInt(m[3], 10) + ", " + m[1]
    );
  }

  function recentFromCommits(commits) {
    var seen = {};
    var result = [];
    for (var i = 0; i < commits.length && result.length < MAX_SHOWN; i++) {
      var commit = commits[i] || {};
      var author = commit.author || null;
      var info = (commit.commit && commit.commit.author) || {};
      var login = author && author.login ? author.login : "";
      var name = login || info.name || "";
      var key = name.toLowerCase();
      if (!name || seen[key] || MAINTAINERS[key]) continue;
      if (/\[bot\]$/.test(name) || (author && author.type === "Bot")) continue;
      seen[key] = true;
      result.push({
        name: name,
        avatar: author && author.avatar_url ? author.avatar_url : "",
        url: author && author.html_url ? author.html_url : "",
        date: info.date || "",
      });
    }
    return result;
  }

  function render(people) {
    if (!people.length) {
      list.innerHTML =
        '<div class="contrib-empty">No recent outside contributors.</div>';
      return;
    }
    var html = "";
    for (var i = 0; i < people.length; i++) {
      var p = people[i];
      var avatar = p.avatar
        ? '<img class="contrib-avatar" src="' +
          escapeHtml(p.avatar) +
          (p.avatar.indexOf("?") === -1 ? "?" : "&") +
          's=64" alt="" />'
        : '<span class="contrib-avatar contrib-avatar-text"><svg viewBox="0 0 32 32"><circle cx="16" cy="12" r="5.5" /><path d="M5.5 29c1.3-6 5.4-9.2 10.5-9.2S25.2 23 26.5 29z" /></svg></span>';
      html +=
        '<div class="contrib-item' +
        (p.url ? "" : " no-link") +
        '" data-url="' +
        escapeHtml(p.url) +
        '">' +
        avatar +
        '<div class="contrib-info"><div class="contrib-name">' +
        escapeHtml(p.name) +
        '</div><div class="contrib-date">Last commit ' +
        escapeHtml(formatDate(p.date)) +
        "</div></div></div>";
    }
    list.innerHTML = html;
    var items = list.querySelectorAll(".contrib-item");
    for (var j = 0; j < items.length; j++) {
      items[j].onclick = function () {
        var url = this.getAttribute("data-url");
        if (url) openUrl(url);
      };
    }
  }

  function readCache() {
    try {
      var cached = JSON.parse(localStorage.getItem(CACHE_KEY) || "null");
      if (cached && cached.time && cached.people) return cached;
    } catch (e) {}
    return null;
  }

  function load() {
    if (loading || loaded) return;
    var cached = readCache();
    if (cached) {
      render(cached.people);
      if (new Date().getTime() - cached.time < CACHE_MS) {
        loaded = true;
        return;
      }
    }
    loading = true;
    var commits = [];

    function finish(ok) {
      loading = false;
      if (ok) {
        var people = recentFromCommits(commits);
        try {
          localStorage.setItem(
            CACHE_KEY,
            JSON.stringify({ time: new Date().getTime(), people: people })
          );
        } catch (e) {}
        loaded = true;
        render(people);
      } else if (!cached) {
        list.innerHTML =
          '<div class="contrib-empty">Couldn&rsquo;t load contributors right now.</div>';
      }
    }

    function fetchPage(page) {
      var xhr = new XMLHttpRequest();
      xhr.open(
        "GET",
        "https://api.github.com/repos/" +
          REPO +
          "/commits?per_page=100&page=" +
          page,
        true
      );
      xhr.onreadystatechange = function () {
        if (xhr.readyState !== 4) return;
        var batch = null;
        if (xhr.status === 200) {
          try {
            batch = JSON.parse(xhr.responseText);
          } catch (e) {}
        }
        if (!Array.isArray(batch)) {
          finish(commits.length > 0);
          return;
        }
        commits = commits.concat(batch);
        if (
          batch.length === 100 &&
          page < MAX_PAGES &&
          recentFromCommits(commits).length < MAX_SHOWN
        ) {
          fetchPage(page + 1);
        } else {
          finish(true);
        }
      };
      xhr.send();
    }

    fetchPage(1);
  }

  if (githubBtn) {
    githubBtn.onclick = function () {
      openUrl("https://github.com/" + REPO + "/graphs/contributors");
    };
  }
  if (versionDisplay && versionDisplay.addEventListener) {
    versionDisplay.addEventListener("click", load);
  }
})();
