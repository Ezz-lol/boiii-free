(function () {
  var REPO = "Ezz-lol/boiii-free";
  var RECENT_MS = 122 * 24 * 60 * 60 * 1000;
  var MAINTAINERS = {
    skwll: true,
    frozedy: true,
    xfrozedyx: true,
    amkillam: true,
    "level-checker": true,
  };
  var list = document.getElementById("contribList");
  var githubBtn = document.getElementById("contribGithubBtn");
  var creditsBtn = document.getElementById("creditsBtn");
  var profile = document.getElementById("contribProfile");
  if (!list || !profile) return;
  var stats = [],
    people = {},
    loading = false,
    loaded = false,
    selected = null;
  function openUrl(url) {
    try {
      window.getExternal().openUrl(url);
    } catch (e) {}
  }
  function valid(name) {
    return /^[A-Za-z0-9][A-Za-z0-9-]*$/.test(name);
  }
  function number(n) {
    return n == null ? "Unavailable" : Number(n).toLocaleString("en-US");
  }
  function person(name) {
    var key = name.toLowerCase();
    if (!people[key]) people[key] = { name: name, recent: null, total: null };
    return people[key];
  }
  function totals(weeks, since) {
    var result = { commits: 0, additions: 0, deletions: 0, active: 0 };
    for (var i = 0; i < weeks.length; i++) {
      var w = weeks[i];
      if (w.w * 1000 < since) continue;
      result.commits += w.c || 0;
      result.additions += w.a || 0;
      result.deletions += w.d || 0;
      if (w.c) result.active++;
    }
    return result;
  }
  function el(tag, cls, text) {
    var node = document.createElement(tag);
    if (cls) node.className = cls;
    if (text != null) node.textContent = text;
    return node;
  }
  function changeBar(s) {
    var bar = el("div", "contrib-change-bar");
    if (!s || !(s.additions + s.deletions)) return bar;
    var a = el("span", "contrib-bar-added"),
      d = el("span", "contrib-bar-removed");
    a.style.width = (100 * s.additions) / (s.additions + s.deletions) + "%";
    d.style.width = (100 * s.deletions) / (s.additions + s.deletions) + "%";
    bar.appendChild(a);
    bar.appendChild(d);
    return bar;
  }
  function activity(p) {
    var panel = el("div", "contrib-activity");
    panel.appendChild(
      el("div", "credits-label", "Weekly commits · last 26 weeks")
    );
    if (!p.weeks || !p.weeks.length) {
      panel.appendChild(el("div", "contrib-date", "Activity unavailable"));
      return panel;
    }
    var weeks = p.weeks.slice(-26),
      max = 1;
    weeks.forEach(function (w) {
      max = Math.max(max, w.c || 0);
    });
    var graph = el("div", "contrib-graph");
    weeks.forEach(function (w) {
      var column = el("div", "contrib-graph-column");
      var bar = el("div", "contrib-graph-bar");
      bar.style.height = Math.max(2, (100 * (w.c || 0)) / max) + "%";
      column.title =
        new Date(w.w * 1000).toLocaleDateString() +
        ": " +
        (w.c || 0) +
        " commits";
      column.appendChild(bar);
      graph.appendChild(column);
    });
    panel.appendChild(graph);
    var axis = el("div", "contrib-graph-axis");
    axis.appendChild(
      el("span", "", new Date(weeks[0].w * 1000).toLocaleDateString())
    );
    axis.appendChild(
      el(
        "span",
        "",
        new Date(weeks[weeks.length - 1].w * 1000).toLocaleDateString()
      )
    );
    panel.appendChild(axis);
    return panel;
  }
  function showProfile(p) {
    selected = p.name;
    document.getElementById("contribProfileName").textContent = p.name;
    document.getElementById("contribProfileAvatar").src =
      "https://github.com/" + p.name + ".png?size=128";
    document.getElementById("contribProfileRole").textContent = MAINTAINERS[
      p.name.toLowerCase()
    ]
      ? "Maintainer"
      : "Contributor";
    var body = document.getElementById("contribProfileStats");
    body.innerHTML = "";
    body.appendChild(activity(p));
    function section(label, s) {
      body.appendChild(el("div", "credits-label contrib-stat-heading", label));
      var grid = el("div", "contrib-stat-grid");
      var fields = [
        ["Commits", "commits", ""],
        ["Lines added", "additions", "contrib-added"],
        ["Lines removed", "deletions", "contrib-removed"],
        ["Active weeks", "active", ""],
      ];
      for (var i = 0; i < fields.length; i++) {
        var f = fields[i],
          cell = el("div", "contrib-stat-cell");
        cell.appendChild(el("div", "contrib-date", f[0]));
        cell.appendChild(
          el("div", "contrib-stat-value " + f[2], number(s ? s[f[1]] : null))
        );
        grid.appendChild(cell);
      }
      body.appendChild(grid);
      body.appendChild(changeBar(s));
    }
    section("Recent activity · 122 days (weekly data)", p.recent);
    section("All-time repository activity", p.total);
    profile.style.display = "block";
    document.getElementById("contribOverview").style.display = "none";
  }
  function back() {
    selected = null;
    profile.style.display = "none";
    document.getElementById("contribOverview").style.display = "";
  }
  function render() {
    var since = Date.now() - RECENT_MS;
    people = {};
    for (var i = 0; i < stats.length; i++) {
      var s = stats[i];
      if (!s.author || !valid(s.author.login) || !Array.isArray(s.weeks))
        continue;
      var p = person(s.author.login);
      p.weeks = s.weeks;
      p.recent = totals(s.weeks, since);
      p.total = totals(s.weeks, 0);
      if (typeof s.total === "number") p.total.commits = s.total;
    }
    var releases = window.launcherReleases || [];
    for (var r = 0; r < releases.length; r++) {
      if (!(Date.parse(releases[r].published_at) >= since)) continue;
      var mentions =
        String(releases[r].body || "").match(/@[A-Za-z0-9][A-Za-z0-9-]*/g) ||
        [];
      for (var m = 0; m < mentions.length; m++) {
        var name = mentions[m].substring(1);
        if (valid(name)) person(name).mentioned = true;
      }
    }
    var period = document.getElementById("contribPeriod").value;
    var sort = document.getElementById("contribSort").value;
    var query = document
      .getElementById("contribSearch")
      .value.toLowerCase()
      .trim();
    var all = Object.keys(people).map(function (key) {
      return people[key];
    });
    var names = all.filter(function (p) {
      return (
        !MAINTAINERS[p.name.toLowerCase()] &&
        (period === "total" || p.mentioned || (p.recent && p.recent.commits))
      );
    });
    var count = names.length;
    names = names.filter(function (p) {
      return p.name.toLowerCase().indexOf(query) !== -1;
    });
    names.sort(function (a, b) {
      if (sort === "name") return a.name.localeCompare(b.name);
      return (
        ((b[period] && b[period][sort]) || 0) -
          ((a[period] && a[period][sort]) || 0) || a.name.localeCompare(b.name)
      );
    });
    document.getElementById("contribCount").textContent =
      names.length + " / " + count;
    document.getElementById("contribSummary").textContent = loaded
      ? stats.length + " contributors in GitHub statistics · Default branch"
      : "GitHub statistics unavailable";
    list.innerHTML = "";
    if (!names.length)
      list.appendChild(
        el(
          "div",
          "contrib-empty",
          query
            ? "No matching contributors."
            : loaded
              ? "No contributors in this period."
              : "Contributor statistics unavailable. Reopen Credits to retry."
        )
      );
    names.forEach(function (p) {
      var card = el("button", "contrib-item");
      card.type = "button";
      var head = el("div", "contrib-card-head");
      var avatar = el("img", "contrib-avatar");
      avatar.src = "https://github.com/" + p.name + ".png?size=96";
      avatar.alt = "";
      var info = el("div", "contrib-info");
      info.appendChild(el("div", "contrib-name", p.name));
      var data = p[period];
      info.appendChild(
        el(
          "div",
          "contrib-date",
          data ? number(data.commits) + " commits" : "Statistics unavailable"
        )
      );
      head.appendChild(avatar);
      head.appendChild(info);
      head.appendChild(el("span", "contrib-arrow", "›"));
      card.appendChild(head);
      if (data) {
        var changes = el("div", "contrib-changes");
        changes.appendChild(
          el("span", "contrib-added", "+" + number(data.additions))
        );
        changes.appendChild(
          el("span", "contrib-removed", "−" + number(data.deletions))
        );
        card.appendChild(changes);
        card.appendChild(changeBar(data));
      }
      card.onclick = function () {
        showProfile(p);
      };
      list.appendChild(card);
    });
    if (selected) showProfile(person(selected));
  }
  function load(attempt) {
    if (loading || loaded) return;
    loading = true;
    var xhr = new XMLHttpRequest();
    xhr.open(
      "GET",
      "https://api.github.com/repos/" + REPO + "/stats/contributors",
      true
    );
    xhr.timeout = 15000;
    xhr.onreadystatechange = function () {
      if (xhr.readyState !== 4) return;
      loading = false;
      if (xhr.status === 202 && attempt < 4) {
        setTimeout(
          function () {
            load(attempt + 1);
          },
          2000 * (attempt + 1)
        );
        return;
      }
      if (xhr.status === 200) {
        try {
          var data = JSON.parse(xhr.responseText);
          if (Array.isArray(data)) {
            stats = data;
            loaded = true;
          }
        } catch (e) {}
      }
      render();
    };
    try {
      xhr.send();
    } catch (e) {
      loading = false;
      render();
    }
  }
  document.getElementById("contribSearch").addEventListener("input", render);
  document.getElementById("contribPeriod").addEventListener("change", render);
  document.getElementById("contribSort").addEventListener("change", render);
  document.getElementById("contribProfileBack").onclick = back;
  document.getElementById("contribProfileGithub").onclick = function () {
    if (selected) openUrl("https://github.com/" + selected);
  };
  var maintainers = document.querySelectorAll(".maintainer-card");
  for (var i = 0; i < maintainers.length; i++) {
    maintainers[i].removeAttribute("onclick");
    maintainers[i].onclick = function () {
      showProfile(
        person(this.querySelector(".maintainer-name").textContent.trim())
      );
    };
  }
  if (githubBtn)
    githubBtn.onclick = function () {
      openUrl("https://github.com/" + REPO + "/graphs/contributors");
    };
  if (creditsBtn)
    creditsBtn.addEventListener("click", function () {
      back();
      if (loaded) render();
      else load(0);
    });
})();
