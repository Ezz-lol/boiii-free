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
  if (!list) return;

  var stats = [];
  var loading = false;

  function openUrl(url) {
    try {
      window.getExternal().openUrl(url);
    } catch (e) {}
  }

  function addContributor(people, name, count) {
    var key = name.toLowerCase();
    if (MAINTAINERS[key] || /\[bot\]$/.test(key)) return;
    if (!people[key]) people[key] = { name: name, count: 0 };
    people[key].count += count;
  }

  function render() {
    var since = new Date().getTime() - RECENT_MS;
    var people = {};
    for (var i = 0; i < stats.length; i++) {
      var commits = 0;
      for (var w = 0; w < stats[i].weeks.length; w++) {
        if (stats[i].weeks[w].w * 1000 > since) commits += stats[i].weeks[w].c;
      }
      if (commits && stats[i].author)
        addContributor(people, stats[i].author.login, commits);
    }
    var releases = window.launcherReleases || [];
    for (var r = 0; r < releases.length; r++) {
      if (Date.parse(releases[r].published_at) < since) continue;
      var mentions =
        String(releases[r].body || "").match(/@[A-Za-z0-9][A-Za-z0-9-]*/g) ||
        [];
      for (var m = 0; m < mentions.length; m++) {
        addContributor(people, mentions[m].substring(1), 0);
      }
    }
    var names = [];
    for (var key in people) names.push(people[key]);
    names.sort(function (a, b) {
      return b.count - a.count;
    });
    if (!names.length) {
      list.innerHTML =
        '<div class="contrib-empty">Couldn&rsquo;t load contributors right now.</div>';
      return;
    }
    var html = "";
    for (var j = 0; j < names.length; j++) {
      html +=
        '<div class="contrib-item" data-url="https://github.com/' +
        names[j].name +
        '"><img class="contrib-avatar" src="https://github.com/' +
        names[j].name +
        '.png?size=64" alt="" /><div class="contrib-info"><div class="contrib-name">' +
        names[j].name +
        "</div></div></div>";
    }
    list.innerHTML = html;
    var items = list.querySelectorAll(".contrib-item");
    for (var k = 0; k < items.length; k++) {
      items[k].onclick = function () {
        openUrl(this.getAttribute("data-url"));
      };
    }
  }

  function load() {
    if (loading || stats.length) return;
    loading = true;
    var xhr = new XMLHttpRequest();
    xhr.open(
      "GET",
      "https://api.github.com/repos/" + REPO + "/stats/contributors",
      true
    );
    xhr.onreadystatechange = function () {
      if (xhr.readyState !== 4) return;
      loading = false;
      if (xhr.status === 200) {
        try {
          stats = JSON.parse(xhr.responseText);
        } catch (e) {}
      }
      render();
    };
    xhr.send();
  }

  if (githubBtn) {
    githubBtn.onclick = function () {
      openUrl("https://github.com/" + REPO + "/graphs/contributors");
    };
  }
  if (creditsBtn && creditsBtn.addEventListener) {
    creditsBtn.addEventListener("click", load);
  }
})();
