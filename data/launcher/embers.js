(function () {
  var canvas = document.getElementById("emberCanvas");
  if (!canvas || !canvas.getContext) return;

  var context;
  try {
    context = canvas.getContext("2d");
  } catch (e) {
    context = null;
  }
  if (!context) {
    canvas.style.display = "none";
    return;
  }

  var FRAME_MS = 50;
  var MAX_EMBERS = 24;
  var embers = [];
  var nextSpawn = 0;
  var timer = null;
  var cleared = true;

  function createSprite(gold) {
    var sprite = document.createElement("canvas");
    sprite.width = 18;
    sprite.height = 32;
    var c = sprite.getContext("2d");
    var glow = c.createRadialGradient(9, 17, 0, 9, 17, 9);
    glow.addColorStop(0, gold ? "rgba(255,194,92,.3)" : "rgba(249,94,18,.26)");
    glow.addColorStop(0.48, "rgba(249,115,22,.1)");
    glow.addColorStop(1, "rgba(249,115,22,0)");
    c.fillStyle = glow;
    c.beginPath();
    c.arc(9, 17, 9, 0, Math.PI * 2);
    c.fill();

    var flame = c.createLinearGradient(9, 5, 9, 27);
    flame.addColorStop(0, "rgba(255,230,170,0)");
    flame.addColorStop(
      0.34,
      gold ? "rgba(255,213,128,.96)" : "rgba(255,151,57,.92)"
    );
    flame.addColorStop(
      0.72,
      gold ? "rgba(255,161,47,.72)" : "rgba(240,69,12,.7)"
    );
    flame.addColorStop(1, "rgba(210,38,5,0)");
    c.fillStyle = flame;
    c.beginPath();
    c.moveTo(9, 4);
    c.bezierCurveTo(13, 11, 12, 20, 9, 28);
    c.bezierCurveTo(6, 21, 5, 12, 9, 4);
    c.fill();
    return sprite;
  }

  var orange = createSprite(false);
  var gold = createSprite(true);

  function spawn(initial) {
    var life = 110 + Math.random() * 80;
    embers.push({
      x: canvas.width * (0.08 + Math.random() * 0.92),
      y:
        canvas.height *
        (initial ? 0.3 + Math.random() * 0.7 : 0.75 + Math.random() * 0.25),
      vx: (Math.random() - 0.5) * 0.3,
      vy: 0.3 + Math.random() * 0.4,
      scale: 0.45 + Math.random() * 0.3,
      life: life,
      maxLife: life,
      gold: Math.random() > 0.72,
    });
  }

  function resize() {
    canvas.width = window.innerWidth;
    canvas.height = window.innerHeight;
  }

  function isActive() {
    var body = document.body;
    if (!body) return false;
    if (document.hidden) return false;
    return !body.classList.contains("reduced-motion");
  }

  function clear() {
    if (cleared) return;
    context.clearRect(0, 0, canvas.width, canvas.height);
    cleared = true;
  }

  function frame() {
    timer = null;
    if (!isActive()) {
      embers.length = 0;
      clear();
      return;
    }

    var now = new Date().getTime();
    if (now >= nextSpawn && embers.length < MAX_EMBERS) {
      spawn(false);
      nextSpawn = now + 280 + Math.random() * 300;
    }

    context.clearRect(0, 0, canvas.width, canvas.height);
    cleared = false;
    for (var i = embers.length - 1; i >= 0; i--) {
      var e = embers[i];
      e.x += e.vx;
      e.y -= e.vy;
      e.life--;
      if (e.life <= 0) {
        embers.splice(i, 1);
        continue;
      }
      context.save();
      context.globalAlpha = Math.min(0.7, (e.life / e.maxLife) * 0.7);
      context.translate(e.x, e.y);
      context.rotate(e.vx * 0.7);
      context.scale(e.scale, e.scale);
      context.drawImage(e.gold ? gold : orange, -9, -16);
      context.restore();
    }
    timer = setTimeout(frame, FRAME_MS);
  }

  function wake() {
    if (timer || !isActive()) return;
    if (!embers.length) {
      for (var i = 0; i < 10; i++) spawn(true);
    }
    timer = setTimeout(frame, 0);
  }

  window.launcherEmbers = { wake: wake };

  resize();
  window.addEventListener("resize", resize);
  document.addEventListener("visibilitychange", wake);
  wake();
})();
