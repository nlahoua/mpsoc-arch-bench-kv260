// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Studio-CAD Three.js Digital Twin: KV260 Carrier + K26C SOM + Official ZynqMP Silicon Floorplan
// 100% offline-capable (uses local /vendor/three.min.js only).
(() => {
  const MOD_NAMES = [
    "01 PS-PL Datapaths",
    "02 Cores, OS & AMP/R5F",
    "03 Cache & Contention",
    "04 Dual-Domain IRQ",
    "05 C/C++/NEON/ASM",
    "06 Compiler Flag Matrix",
    "07 Roofline & Vitis HLS",
    "08 Frontend Overhead",
    "09 Dual-R5F & FreeRTOS",
    "10 Series Stress & QoS",
  ];

  const PATH_DEFS = [
    [0, "HPM0 FPD",  0x22d3ee, [-0.96, 0.14, -0.56], [-0.68, 0.14,  0.49], 0.34, 0.72],
    [1, "HPM1 128b", 0x38bdf8, [-1.24, 0.14, -0.56], [-1.24, 0.14,  0.49], 0.38, 0.90],
    [2, "HPM0 LPD",  0xf59e0b, [-1.16, 0.14, -0.05], [-0.68, 0.14,  0.49], 0.28, 0.65],
    [3, "ACP → L2",  0x10b981, [-0.12, 0.14,  0.49], [-0.68, 0.14, -0.37], 0.42, 1.05],
    [4, "HPC0 CCI",  0xa78bfa, [ 0.44, 0.14,  0.49], [-1.00, 0.14, -0.37], 0.48, 0.95],
    [5, "HP0 DDR4",  0xf43f5e, [ 1.04, 0.14,  0.49], [-0.10, 0.14, -0.70], 0.50, 1.15],
    [6, "HP1 HLS",   0xec4899, [ 0.86, 0.14,  0.86], [-0.10, 0.14, -0.55], 0.54, 1.00],
    [7, "IRQ → A53", 0xfacc15, [-0.68, 0.14,  0.49], [-1.26, 0.14, -0.37], 0.30, 1.25],
    [8, "IRQ → R5F", 0xfb923c, [-0.68, 0.14,  0.49], [-0.96, 0.14, -0.05], 0.22, 1.35],
    [9, "IPC BRAM",  0x14b8a6, [-1.24, 0.14,  0.49], [-0.96, 0.14, -0.05], 0.26, 0.80],
    [10, "ILA / VIO",0x84cc16, [-0.20, 0.14,  0.86], [-0.68, 0.14,  0.49], 0.24, 0.65],
  ];

  const MODE_META = {
    0: { hex: "#64748b", num: 0x475569, tag: "OFF" },
    1: { hex: "#3b82f6", num: 0x3b82f6, tag: "SMP" },
    2: { hex: "#10b981", num: 0x10b981, tag: "ISOL-RT" },
    3: { hex: "#a78bfa", num: 0xa78bfa, tag: "AMP-EL1" },
    4: { hex: "#f59e0b", num: 0xf59e0b, tag: "SPLIT-BM" },
    5: { hex: "#22d3ee", num: 0x22d3ee, tag: "FREERTOS" },
    6: { hex: "#fb923c", num: 0xfb923c, tag: "LOCKSTEP" },
  };

  let activePaths = (1 << 3) | (1 << 7) | (1 << 9);
  let camYaw = 28, camPitch = 30, camDist = 7.05, explode = 0.85;
  let autoOrbit = true, dragging = false, lastX = 0, lastY = 0;
  let showLabels = true;
  let ws = null;
  let pwrHist = [];
  let lastConsoleKey = "";
  let plTempC = 27.0;

  // Build Module 01..08 checklist
  const modList = document.getElementById("mod-list");
  MOD_NAMES.forEach((name, idx) => {
    const id = idx + 1;
    const el = document.createElement("div");
    el.className = "mod-item";
    el.id = `mod-${id}`;
    el.innerHTML =
      `<div class="mod-top">` +
        `<span class="mod-name">${name}</span>` +
        `<div class="mod-actions">` +
          `<span id="mbadge-${id}" class="m-badge">WAIT</span>` +
          `<button class="m-play" title="Run Module ${id}" data-mod="${id}">▶</button>` +
        `</div>` +
      `</div>` +
      `<div id="msum-${id}" class="mod-sum">Waiting...</div>` +
      `<div class="m-bar"><div id="mbar-${id}"></div></div>`;
    el.querySelector(".m-play").onclick = () => startRun(String(id));
    modList.appendChild(el);
  });

  // Build all 6 physical CPU core bars (4x A53 + Dual R5F_0/1)
  const coresBox = document.getElementById("cores-box");
  ["A53-0", "A53-1", "A53-2", "A53-3", "R5F-0", "R5F-1"].forEach((n, i) => {
    const row = document.createElement("div");
    row.className = "core-row";
    row.innerHTML =
      `<span style="width:42px">${n}</span>` +
      `<div class="bar-bg"><div id="cbar-${i}" class="bar-fill" style="background:#3b82f6"></div></div>` +
      `<span id="ctxt-${i}" style="width:34px;text-align:right">0%</span>` +
      `<span id="cmode-${i}" class="mode-chip">SMP</span>`;
    coresBox.appendChild(row);
  });

  // Path highlight toggle buttons
  const pathBox = document.getElementById("path-btns");
  const pathBtnEls = {};
  PATH_DEFS.forEach(([bit, label, rgb]) => {
    const b = document.createElement("button");
    const colHex = `#${rgb.toString(16).padStart(6, "0")}`;
    b.className = "pbtn" + ((activePaths & (1 << bit)) ? " on" : "");
    b.innerHTML = `<span class="dot" style="background:${(activePaths & (1 << bit)) ? colHex : '#334155'}"></span><span>${label}</span>`;
    b.onclick = () => {
      activePaths ^= (1 << bit);
      syncPathButtons();
      sendSync({ paths: activePaths });
    };
    pathBox.appendChild(b);
    pathBtnEls[bit] = { el: b, dot: b.querySelector(".dot"), colHex };
  });

  function syncPathButtons() {
    PATH_DEFS.forEach(([bit]) => {
      const on = !!(activePaths & (1 << bit));
      const p = pathBtnEls[bit];
      p.el.classList.toggle("on", on);
      p.dot.style.background = on ? p.colHex : "#334155";
      p.dot.style.boxShadow = on ? `0 0 7px ${p.colHex}` : "none";
    });
  }

  async function startRun(target) {
    const profile = document.getElementById("profile-sel").value;
    const runs = parseInt(document.getElementById("runs-sel").value || "1", 10);
    try {
      const r = await fetch("/api/run/start", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ target, profile, runs: target === "all" ? runs : 1 }),
      });
      if (!r.ok) {
        const d = await r.json().catch(() => ({}));
        appendLocalLog(`[err] Start failed: ${d.error || r.status}`);
      }
    } catch (e) {
      appendLocalLog(`[err] REST /api/run/start: ${e}`);
    }
  }
  async function openStatsModal() {
    const bg = document.getElementById("stats-modal");
    const body = document.getElementById("modal-body");
    bg.classList.add("open");
    body.innerHTML = "Loading statistical summary (/api/stats) …";
    try {
      const r = await fetch("/api/stats");
      const d = await r.json();
      const entries = Object.entries(d.metrics || {});
      if (!entries.length) {
        body.innerHTML = `<p>No multi-run summary available yet (currently run ${d.runs || 0}/${d.run_total || 100}).</p>`;
        return;
      }
      let rows = entries.map(([k, v]) =>
        `<tr><td>${escapeHtml(k)}</td><td>${escapeHtml(v.unit || "")}</td>` +
        `<td>${(v.mean || 0).toFixed(2)}</td><td>${(v.sd || 0).toFixed(2)}</td>` +
        `<td>±${(v.ci95 || 0).toFixed(2)}</td><td style="color:${v.cv_pct < 2 ? '#10b981' : (v.cv_pct < 10 ? '#f59e0b' : '#f43f5e')}">${(v.cv_pct || 0).toFixed(2)}%</td>` +
        `<td>${(v.min || 0).toFixed(2)}</td><td>${(v.max || 0).toFixed(2)}</td></tr>`
      ).join("");
      body.innerHTML =
        `<p><strong>Independent Silicon Runs:</strong> N = ${d.runs} &nbsp;|&nbsp; Green: CV &lt; 2% (deterministic), Amber: 2–10%, Red: &gt; 10% (OS/tail variance)</p>` +
        `<table class="modal-tbl"><thead><tr><th>Metric</th><th>Unit</th><th>Mean (µ)</th><th>SD (σ)</th><th>95% CI</th><th>CV%</th><th>Min</th><th>Worst-of-N</th></tr></thead><tbody>${rows}</tbody></table>`;
    } catch (e) {
      body.innerHTML = `<p style="color:#f43f5e">Error loading stats: ${escapeHtml(e)}</p>`;
    }
  }
  document.getElementById("btn-stats-modal").onclick = openStatsModal;
  document.getElementById("btn-close-modal").onclick = () => document.getElementById("stats-modal").classList.remove("open");
  async function stopRun() {
    try { await fetch("/api/run/stop", { method: "POST" }); }
    catch (e) { appendLocalLog(`[err] Stop failed: ${e}`); }
  }
  document.getElementById("btn-start-all").onclick = () => startRun("all");
  document.getElementById("btn-stop").onclick = () => stopRun();

  const explodeSlider = document.getElementById("explode-slider");
  const explodeVal = document.getElementById("explode-val");
  explodeSlider.oninput = () => {
    explode = parseFloat(explodeSlider.value);
    explodeVal.textContent = `${Math.round(explode * 100)}%`;
    updateExplode();
    sendSync({ cam: { yaw: camYaw, pitch: camPitch, dist: camDist, explode } });
  };

  document.getElementById("btn-labels").onclick = e => {
    showLabels = !showLabels;
    e.target.textContent = showLabels ? "Labels ON" : "Labels OFF";
    document.getElementById("labels-layer").style.display = showLabels ? "block" : "none";
  };

  document.querySelectorAll("[data-cam]").forEach(btn => {
    btn.onclick = () => {
      const mode = btn.getAttribute("data-cam");
      if (mode === "iso") { camYaw = 28; camPitch = 30; camDist = 7.05; autoOrbit = false; }
      else if (mode === "top") { camYaw = 0; camPitch = 80; camDist = 4.9; autoOrbit = false; }
      else if (mode === "pspl") { camYaw = -10; camPitch = 24; camDist = 4.2; autoOrbit = false; }
      else if (mode === "auto") { autoOrbit = true; }
      updateCamera();
      sendSync({ cam: { yaw: camYaw, pitch: camPitch, dist: camDist, explode, auto: autoOrbit } });
    };
  });

  // ========================================================================
  // Studio-CAD Three.js Scene Setup
  // ========================================================================
  function makeStudioBackdrop() {
    const cv = document.createElement("canvas");
    cv.width = 512; cv.height = 512;
    const ctx = cv.getContext("2d");
    const g = ctx.createRadialGradient(256, 236, 20, 256, 256, 360);
    g.addColorStop(0.0, "#142238");
    g.addColorStop(0.45, "#0b1322");
    g.addColorStop(1.0, "#05080f");
    ctx.fillStyle = g;
    ctx.fillRect(0, 0, 512, 512);
    return new THREE.CanvasTexture(cv);
  }

  const scene = new THREE.Scene();
  scene.background = makeStudioBackdrop();
  scene.fog = new THREE.FogExp2(0x070c16, 0.045);

  const camera = new THREE.PerspectiveCamera(38, window.innerWidth / window.innerHeight, 0.1, 45);
  const renderer = new THREE.WebGLRenderer({ antialias: true });
  renderer.setSize(window.innerWidth, window.innerHeight);
  renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
  document.getElementById("viewport").appendChild(renderer.domElement);

  // 3-Point Studio Lighting (Key + Cool Rim + Warm Fill + Hemisphere)
  scene.add(new THREE.HemisphereLight(0x9fc2e8, 0x162032, 0.72));
  const key = new THREE.DirectionalLight(0xffffff, 1.05);
  key.position.set(-4.5, 8.5, 5.5);
  scene.add(key);
  const fill = new THREE.DirectionalLight(0xf6c382, 0.42);
  fill.position.set(6.5, 4.0, -5.5);
  scene.add(fill);
  const rim = new THREE.DirectionalLight(0x22d3ee, 0.46);
  rim.position.set(4.0, -2.0, 8.5);
  scene.add(rim);

  // Metrology CAD Grid + 360 deg Compass Ring
  const grid = new THREE.GridHelper(7.2, 14, 0x284366, 0x152236);
  grid.position.y = -1.22;
  scene.add(grid);
  const compassGeo = new THREE.RingGeometry(2.90, 2.95, 64);
  const compass = new THREE.Mesh(
    compassGeo,
    new THREE.MeshBasicMaterial({ color: 0x22d3ee, transparent: true, opacity: 0.25, side: THREE.DoubleSide })
  );
  compass.rotation.x = -Math.PI / 2;
  compass.position.y = -1.215;
  scene.add(compass);

  function cadBox(w, h, d, color, x, y, z, opts = {}) {
    const mat = new THREE.MeshStandardMaterial({
      color,
      roughness: opts.rough ?? 0.36,
      metalness: opts.metal ?? 0.55,
      emissive: new THREE.Color(opts.emissive ?? 0x000000),
      emissiveIntensity: opts.emInt ?? 0.0,
      transparent: (opts.opacity ?? 1.0) < 1.0,
      opacity: opts.opacity ?? 1.0,
    });
    const mesh = new THREE.Mesh(new THREE.BoxGeometry(w, h, d), mat);
    mesh.position.set(x, y, z);
    if (opts.edge) {
      const edges = new THREE.EdgesGeometry(mesh.geometry);
      mesh.add(new THREE.LineSegments(edges, new THREE.LineBasicMaterial({ color: opts.edge, transparent: true, opacity: opts.edgeAlpha ?? 0.45 })));
    }
    return mesh;
  }

  function cadCyl(rTop, rBot, h, color, x, y, z, segs = 16, metal = 0.8) {
    const m = new THREE.Mesh(
      new THREE.CylinderGeometry(rTop, rBot, h, segs),
      new THREE.MeshStandardMaterial({ color, roughness: 0.28, metalness: metal })
    );
    m.position.set(x, y, z);
    return m;
  }

  // Layer 0: KV260 Vision AI Carrier PCB
  const gCarrier = new THREE.Group();
  gCarrier.add(cadBox(4.4, 0.10, 3.0, 0x0b3a2b, 0, 0, 0, { rough: 0.55, metal: 0.15, edge: 0x10b981, edgeAlpha: 0.25 }));
  gCarrier.add(cadBox(4.32, 0.01, 0.04, 0xd4af37, 0, 0.052,  1.46, { metal: 0.9, rough: 0.2 }));
  gCarrier.add(cadBox(4.32, 0.01, 0.04, 0xd4af37, 0, 0.052, -1.46, { metal: 0.9, rough: 0.2 }));
  [[-2.02,-1.32],[2.02,-1.32],[2.02,1.32],[-2.02,1.32]].forEach(([sx,sz]) => gCarrier.add(cadCyl(0.08, 0.08, 0.26, 0xd4af37, sx, -0.01, sz, 12, 0.9)));
  // RJ45 MagJack + LEDs
  gCarrier.add(cadBox(0.56, 0.30, 0.48, 0x94a3b8, -1.85, 0.20, -0.88, { metal: 0.85, rough: 0.25 }));
  gCarrier.add(cadBox(0.04, 0.18, 0.30, 0x0f172a, -2.12, 0.19, -0.88, { metal: 0.1 }));
  gCarrier.add(cadBox(0.05, 0.04, 0.06, 0x10b981, -2.11, 0.31, -1.04, { emissive: 0x10b981, emInt: 0.9 }));
  gCarrier.add(cadBox(0.05, 0.04, 0.06, 0xf59e0b, -2.11, 0.31, -0.72, { emissive: 0xf59e0b, emInt: 0.8 }));
  // HDMI/DP/USB3/JTAG/12V/MIPI
  gCarrier.add(cadBox(0.46, 0.20, 0.44, 0x94a3b8, -1.88, 0.15, -0.18, { metal: 0.85, rough: 0.25 }));
  gCarrier.add(cadBox(0.46, 0.18, 0.36, 0x334155, -1.88, 0.14,  0.34, { metal: 0.65 }));
  gCarrier.add(cadBox(0.50, 0.34, 0.40, 0x94a3b8, -1.86, 0.22,  0.90, { metal: 0.85, rough: 0.25 }));
  gCarrier.add(cadBox(0.03, 0.05, 0.26, 0x2563eb, -2.11, 0.28,  0.90));
  gCarrier.add(cadBox(0.03, 0.05, 0.26, 0x2563eb, -2.11, 0.16,  0.90));
  gCarrier.add(cadBox(0.34, 0.14, 0.26, 0x94a3b8, -1.05, 0.12,  1.28, { metal: 0.8 }));
  gCarrier.add(cadBox(0.42, 0.24, 0.34, 0x0f172a,  1.62, 0.17,  1.12, { metal: 0.25 }));
  for (let i = 0; i < 3; ++i) gCarrier.add(cadBox(0.22, 0.08, 0.36, 0x1e293b, 1.85, 0.09, -0.75 + i * 0.55));
  [-0.58, 0.58].forEach(z => {
    gCarrier.add(cadBox(1.95, 0.08, 0.16, 0x0f172a, 0, 0.09, z, { metal: 0.2 }));
    gCarrier.add(cadBox(1.82, 0.01, 0.08, 0xd4af37, 0, 0.132, z, { metal: 0.92, rough: 0.2 }));
  });
  scene.add(gCarrier);

  // Layer 1: K26C Commercial SOM + 4x DDR4 + INA260 + XCK26 + Spinning 9-Blade Fan
  const gSom = new THREE.Group();
  gSom.add(cadBox(3.30, 0.085, 2.24, 0x162032, 0, 0, 0, { rough: 0.45, metal: 0.25, edge: 0x38bdf8, edgeAlpha: 0.22 }));
  gSom.add(cadBox(3.22, 0.008, 0.03, 0xd4af37, 0, 0.044, 1.09, { metal: 0.9, rough: 0.2 }));
  gSom.add(cadBox(1.48, 0.075, 1.48, 0x0e1522, -0.22, 0.08, 0, { metal: 0.4, rough: 0.3 }));
  for (let i = -4; i <= 4; ++i) {
    gSom.add(cadBox(0.04, 0.014, 0.04, 0xd4af37, -0.22 + i * 0.15, 0.046,  0.72, { metal: 0.95 }));
    gSom.add(cadBox(0.04, 0.014, 0.04, 0xd4af37, -0.22 + i * 0.15, 0.046, -0.72, { metal: 0.95 }));
  }
  gSom.add(cadBox(1.24, 0.055, 1.24, 0x64748b, -0.22, 0.145, 0, { metal: 0.82, rough: 0.24 }));
  for (let i = -5; i <= 5; ++i) {
    if (Math.abs(i) < 3) continue;
    gSom.add(cadBox(0.042, 0.08, 1.16, 0x1e293b, -0.22 + i * 0.105, 0.21, 0, { metal: 0.72, rough: 0.32 }));
  }
  for (let i = 0; i < 4; ++i) gSom.add(cadBox(0.24, 0.09, 0.22, 0x334155, -1.28, 0.085, -0.68 + i * 0.34));
  for (let i = 0; i < 5; ++i) gSom.add(cadBox(0.09, 0.035, 0.16, 0xb87333, -1.46, 0.06, -0.72 + i * 0.28, { metal: 0.85 }));

  const ddrMeshes = [];
  for (let i = 0; i < 4; ++i) {
    const dm = cadBox(0.64, 0.068, 0.37, 0x111827, 1.06, 0.075, -0.69 + i * 0.46, { metal: 0.5, edge: 0x334155 });
    gSom.add(dm);
    ddrMeshes.push(dm);
  }
  const inaBox = cadBox(0.28, 0.06, 0.24, 0x10b981, -1.28, 0.075, 0.72, { emissive: 0x10b981, emInt: 0.35 });
  gSom.add(inaBox);
  gSom.add(cadBox(0.12, 0.032, 0.20, 0xb87333, -1.04, 0.062, 0.72, { metal: 0.9 }));

  // Spinning 9-Blade Cooling Fan Rotor
  const fanGroup = new THREE.Group();
  fanGroup.position.set(-0.22, 0.21, 0);
  fanGroup.add(cadCyl(0.12, 0.13, 0.055, 0x475569, 0, 0, 0, 18, 0.85));
  for (let i = 0; i < 9; ++i) {
    const blade = cadBox(0.28, 0.012, 0.09, 0x38bdf8, 0.24, 0, 0, { metal: 0.72, rough: 0.28, emissive: 0x0ea5e9, emInt: 0.15 });
    blade.rotation.x = 0.28;
    const holder = new THREE.Group();
    holder.rotation.y = (i / 9) * Math.PI * 2;
    holder.add(blade);
    fanGroup.add(holder);
  }
  gSom.add(fanGroup);
  scene.add(gSom);

  // Layer 2: Official Zynq UltraScale+ MPSoC Silicon Die Floorplan
  const gDie = new THREE.Group();
  gDie.add(cadBox(3.36, 0.07, 2.28, 0x0d1524, 0, 0, 0, { metal: 0.88, rough: 0.16, edge: 0x38bdf8, edgeAlpha: 0.35 }));
  // PS Outer Frame (upper/back half)
  gDie.add(cadBox(3.22, 0.02, 1.18, 0x283a54, 0, 0.038, -0.46, { metal: 0.6, edge: 0x64748b }));
  gDie.add(cadBox(1.12, 0.018, 0.70, 0x2d3a61, -0.98, 0.052, -0.65, { edge: 0x6366f1 })); // APU
  gDie.add(cadBox(1.12, 0.018, 0.34, 0x214c60, -0.98, 0.052, -0.05, { edge: 0x38bdf8 })); // RPU
  gDie.add(cadBox(0.52, 0.018, 0.70, 0x365c26, -0.10, 0.052, -0.65, { edge: 0x84cc16 })); // Memory
  gDie.add(cadBox(0.76, 0.018, 0.70, 0x164c50,  0.60, 0.052, -0.65, { edge: 0x2dd4bf })); // Mali-400
  gDie.add(cadBox(0.42, 0.052, 0.30, 0xb8933a, -0.15, 0.075, -0.05, { edge: 0xfde047 })); // PMU
  gDie.add(cadBox(0.40, 0.052, 0.30, 0xa66e38,  0.32, 0.075, -0.05, { edge: 0xf59e0b })); // CSU
  gDie.add(cadBox(0.40, 0.052, 0.30, 0x64748b,  0.78, 0.075, -0.05, { edge: 0xcbd5e1 })); // Sys/ADMA
  // HS & General Connectivity IO Column
  gDie.add(cadBox(0.50, 0.018, 1.06, 0x475569, 1.31, 0.052, -0.46, { edge: 0x94a3b8 }));
  for (let i = 0; i < 6; ++i) gDie.add(cadBox(0.42, 0.036, 0.12, i < 3 ? 0x94a3b8 : 0x64748b, 1.31, 0.074, -0.88 + i * 0.165));

  // Gold PS-PL AXI Domain Crossing Bridge
  gDie.add(cadBox(3.22, 0.022, 0.05, 0xf59e0b, 0, 0.048, 0.165, { metal: 0.92, rough: 0.2 }));
  for (let i = -14; i <= 14; ++i) gDie.add(cadBox(0.038, 0.026, 0.085, 0xfde047, i * 0.105, 0.068, 0.165, { metal: 0.95 }));

  // Gold/Amber PL Outer Perimeter Rail (mirrors yellow PL section in official ZynqMP diagram)
  gDie.add(cadBox(3.24, 0.03, 0.045, 0xf59e0b, 0, 0.045, 1.05, { metal: 0.85 }));
  gDie.add(cadBox(0.045, 0.03, 0.86, 0xf59e0b, -1.60, 0.045, 0.63, { metal: 0.85 }));
  gDie.add(cadBox(0.045, 0.03, 0.86, 0xf59e0b,  1.60, 0.045, 0.63, { metal: 0.85 }));

  // PL Fabric CLB/DSP Micro-Grid
  const plBase = cadBox(3.16, 0.022, 0.82, 0x1e3a5f, 0, 0.044, 0.63, { metal: 0.6, rough: 0.32 });
  gDie.add(plBase);
  for (let col = 0; col < 24; ++col) {
    gDie.add(cadBox(0.07, 0.008, 0.74, 0x284b7a, -1.46 + col * 0.127, 0.058, 0.63, { metal: 0.72, rough: 0.28 }));
  }

  // 4x Detailed Cortex-A53 Macro-Tiles
  const coreMeshes = [];
  for (let i = 0; i < 4; ++i) {
    const ax = -1.38 + i * 0.265, az = -0.73;
    const cm = cadBox(0.235, 0.068, 0.44, 0x3b82f6, ax, 0.088, az, { metal: 0.72, edge: 0xe2e8f0, emissive: 0x3b82f6, emInt: 0.2 });
    cm.add(cadBox(0.19, 0.016, 0.14, 0xf8fafc, 0, 0.042, -0.12, { metal: 0.88 }));
    cm.add(cadBox(0.08, 0.016, 0.14, 0xcbd5e1, -0.05, 0.042, 0.09, { metal: 0.8 }));
    cm.add(cadBox(0.08, 0.016, 0.14, 0x94a3b8,  0.05, 0.042, 0.09, { metal: 0.8 }));
    gDie.add(cm);
    coreMeshes.push(cm);
  }
  gDie.add(cadBox(0.24, 0.048, 0.12, 0x6366f1, -1.39, 0.082, -0.37)); // GIC-400
  gDie.add(cadBox(0.18, 0.048, 0.12, 0x818cf8, -1.16, 0.082, -0.37)); // SCU
  const cciMesh = cadBox(0.21, 0.052, 0.125, 0xa78bfa, -0.95, 0.084, -0.37, { emissive: 0xa78bfa, emInt: 0.1 });
  gDie.add(cciMesh);
  const l2Mesh = cadBox(0.36, 0.052, 0.125, 0x06b6d4, -0.64, 0.084, -0.37, { emissive: 0x06b6d4, emInt: 0.2 });
  for (let k = 0; k < 8; ++k) l2Mesh.add(cadBox(0.028, 0.012, 0.095, 0x67e8f9, -0.15 + k * 0.043, 0.032, 0));
  gDie.add(l2Mesh);

  // RPU Dual Cortex-R5F_0 (left) + Cortex-R5F_1 (right)
  const r5Mesh0 = cadBox(0.46, 0.064, 0.28, 0xf59e0b, -1.24, 0.088, -0.05, { emissive: 0xf59e0b, emInt: 0.25, edge: 0xfde047 });
  r5Mesh0.add(cadBox(0.30, 0.014, 0.10, 0xfde047, 0, 0.038, 0.07));
  gDie.add(r5Mesh0);
  const r5Mesh1 = cadBox(0.44, 0.064, 0.28, 0xf59e0b, -0.68, 0.088, -0.05, { emissive: 0xf59e0b, emInt: 0.22, edge: 0xfde047 });
  r5Mesh1.add(cadBox(0.28, 0.014, 0.10, 0xfde047, 0, 0.038, 0.07));
  gDie.add(r5Mesh1);
  const r5Meshes = [r5Mesh0, r5Mesh1];

  // Memory & Mali-400 MP2
  const ddrcMesh = cadBox(0.42, 0.058, 0.34, 0x84cc16, -0.10, 0.084, -0.76, { emissive: 0x84cc16, emInt: 0.1 });
  gDie.add(ddrcMesh);
  gDie.add(cadBox(0.42, 0.048, 0.22, 0x4ade80, -0.10, 0.082, -0.44));
  const maliMesh = cadBox(0.28, 0.054, 0.28, 0x2dd4bf, 0.43, 0.084, -0.76, { emissive: 0x2dd4bf, emInt: 0.22 });
  gDie.add(maliMesh);
  gDie.add(cadBox(0.28, 0.054, 0.28, 0x14b8a6, 0.77, 0.084, -0.76, { emissive: 0x14b8a6, emInt: 0.18 }));
  gDie.add(cadBox(0.62, 0.046, 0.20, 0x0d9488, 0.60, 0.080, -0.46));

  // 7 Detailed PL IP Macro-Blocks
  const ipMeshes = [
    [-1.24, 0.49, 0.50, 0.36, 0x38bdf8, (1 << 1) | (1 << 9)],
    [-0.68, 0.49, 0.46, 0.36, 0xfacc15, (1 << 0) | (1 << 2) | (1 << 7) | (1 << 8)],
    [-0.12, 0.49, 0.46, 0.36, 0x10b981, (1 << 3)],
    [ 0.44, 0.49, 0.46, 0.36, 0xa78bfa, (1 << 4)],
    [ 1.04, 0.49, 0.54, 0.36, 0xf43f5e, (1 << 5)],
    [ 0.86, 0.86, 0.90, 0.26, 0xec4899, (1 << 6)],
    [-0.20, 0.86, 0.96, 0.26, 0x84cc16, (1 << 10)],
  ].map(([x, z, w, d, rgb, mask]) => {
    const m = cadBox(w, 0.088, d, rgb, x, 0.095, z, { metal: 0.72, edge: 0xffffff, edgeAlpha: 0.35, emissive: rgb, emInt: 0.08 });
    m.add(cadBox(w * 0.76, 0.012, 0.05, 0xf8fafc, 0, 0.048, 0, { metal: 0.92 }));
    gDie.add(m);
    return { m, mask, rgb };
  });
  scene.add(gDie);

  // Vertical Exploded Layer Laser Guides
  const guideMat = new THREE.LineDashedMaterial({ color: 0x22d3ee, transparent: true, opacity: 0.42, dashSize: 0.12, gapSize: 0.08 });
  const guideLines = [[-1.58,-1.04],[1.58,-1.04],[1.58,1.04],[-1.58,1.04]].map(([gx,gz]) => {
    const geo = new THREE.BufferGeometry().setFromPoints([new THREE.Vector3(gx, -0.82, gz), new THREE.Vector3(gx, 1.12, gz)]);
    const ln = new THREE.Line(geo, guideMat);
    ln.computeLineDistances();
    scene.add(ln);
    return ln;
  });

  // 11 Smooth Waveguide Tubes + 4 Oriented Energy Capsules per Path
  const capGeo = new THREE.ConeGeometry(0.036, 0.16, 10);
  capGeo.rotateX(Math.PI / 2); // align cone tip along +Z for lookAt()
  const conduits = PATH_DEFS.map(([bit, , color, p0, p1, arcH, speed]) => {
    const curve = new THREE.QuadraticBezierCurve3(
      new THREE.Vector3(...p0),
      new THREE.Vector3((p0[0] + p1[0]) * 0.5, Math.max(p0[1], p1[1]) + arcH, (p0[2] + p1[2]) * 0.5),
      new THREE.Vector3(...p1)
    );
    const tube = new THREE.Mesh(
      new THREE.TubeGeometry(curve, 24, 0.019, 8, false),
      new THREE.MeshBasicMaterial({ color, transparent: true, opacity: 0.16 })
    );
    gDie.add(tube);
    const capsules = [];
    for (let k = 0; k < 4; ++k) {
      const cap = new THREE.Mesh(capGeo, new THREE.MeshBasicMaterial({ color }));
      gDie.add(cap);
      capsules.push(cap);
    }
    return { bit, curve, tube, capsules, speed };
  });

  // Floating 3D Component Callout Labels
  const labelsLayer = document.getElementById("labels-layer");
  const labelDefs = [
    ["PS: 4× Cortex-A53 + NEON", new THREE.Vector3(-0.98, 0.24, -0.73), "#3b82f6"],
    ["1MB L2 + CCI-400",         new THREE.Vector3(-0.72, 0.22, -0.37), "#06b6d4"],
    ["Dual R5F_0/1 · 256K TCM",  new THREE.Vector3(-0.96, 0.22, -0.05), "#f59e0b"],
    ["Mali-400 MP2",             new THREE.Vector3( 0.60, 0.22, -0.62), "#2dd4bf"],
    ["DDR4 Ctrl + OCM",          new THREE.Vector3(-0.10, 0.22, -0.68), "#84cc16"],
    ["ACP 64B Push",             new THREE.Vector3(-0.12, 0.26,  0.49), "#10b981"],
    ["HPC0 / HP0 128b DMA",      new THREE.Vector3( 0.74, 0.26,  0.49), "#f43f5e"],
    ["Vitis HLS (40 DSP)",       new THREE.Vector3( 0.86, 0.26,  0.86), "#ec4899"],
    ["AMS + ILA / VIO",          new THREE.Vector3(-0.20, 0.26,  0.86), "#84cc16"],
  ].map(([text, localPos, col]) => {
    const el = document.createElement("div");
    el.className = "lbl3d";
    el.style.borderColor = col;
    el.textContent = text;
    labelsLayer.appendChild(el);
    return { el, localPos };
  });

  function updateExplode() {
    gCarrier.position.y = -0.88 * explode;
    gSom.position.y = 0.0;
    gDie.position.y = 0.96 * explode + 0.16;
    guideLines.forEach(ln => { ln.visible = explode > 0.12; ln.scale.y = Math.max(0.05, explode); });
  }
  updateExplode();

  function updateCamera() {
    const yaw = camYaw * Math.PI / 180;
    const pitch = Math.max(8, Math.min(82, camPitch)) * Math.PI / 180;
    camera.position.set(
      camDist * Math.cos(pitch) * Math.sin(yaw),
      camDist * Math.sin(pitch),
      camDist * Math.cos(pitch) * Math.cos(yaw)
    );
    camera.lookAt(0, 0.10 * explode, 0);
  }
  updateCamera();

  renderer.domElement.addEventListener("pointerdown", e => { dragging = true; autoOrbit = false; lastX = e.clientX; lastY = e.clientY; });
  window.addEventListener("pointerup", () => { dragging = false; });
  window.addEventListener("pointermove", e => {
    if (!dragging) return;
    camYaw -= (e.clientX - lastX) * 0.4;
    camPitch = Math.max(8, Math.min(82, camPitch + (e.clientY - lastY) * 0.35));
    lastX = e.clientX; lastY = e.clientY;
    updateCamera();
    sendSync({ cam: { yaw: camYaw, pitch: camPitch, dist: camDist, explode } });
  });
  renderer.domElement.addEventListener("wheel", e => {
    camDist = Math.max(2.6, Math.min(11.0, camDist + e.deltaY * 0.004));
    updateCamera();
    sendSync({ cam: { yaw: camYaw, pitch: camPitch, dist: camDist, explode } });
  }, { passive: true });
  window.addEventListener("resize", () => {
    camera.aspect = window.innerWidth / window.innerHeight;
    camera.updateProjectionMatrix();
    renderer.setSize(window.innerWidth, window.innerHeight);
  });

  function appendLocalLog(txt) {
    const box = document.getElementById("console-log");
    const d = document.createElement("div");
    d.textContent = txt;
    box.appendChild(d);
    box.scrollTop = box.scrollHeight;
  }

  function connectWs() {
    const proto = location.protocol === "https:" ? "wss" : "ws";
    ws = new WebSocket(`${proto}://${location.host}/ws`);
    const st = document.getElementById("ws-status");
    ws.onopen = () => { st.textContent = "WS: LIVE"; st.style.color = "#10b981"; };
    ws.onclose = () => { st.textContent = "WS: retry…"; st.style.color = "#f43f5e"; setTimeout(connectWs, 1500); };
    ws.onmessage = ev => { try { applyState(JSON.parse(ev.data)); } catch (_) {} };
  }
  function sendSync(obj) {
    if (ws && ws.readyState === 1) ws.send(JSON.stringify(obj));
  }
  function fmtTime(sec) {
    const s = Math.max(0, Math.floor(sec || 0));
    return `${String(Math.floor(s / 60)).padStart(2, "0")}:${String(s % 60).padStart(2, "0")}`;
  }

  function applyState(s) {
    activePaths = s.paths || 0;
    syncPathButtons();

    const pill = document.getElementById("state-pill");
    const active = !!s.runner_active || s.runner_state === 1;
    pill.className = "state-pill";
    if (active) { pill.classList.add("active"); pill.textContent = "▶ RUNNING"; }
    else if (s.runner_state === 2) { pill.classList.add("done"); pill.textContent = "✓ COMPLETE"; }
    else if (s.runner_state === 3) { pill.classList.add("stopped"); pill.textContent = "● STOPPED"; }
    else { pill.textContent = "● READY"; }

    document.getElementById("btn-start-all").disabled = active;
    document.getElementById("btn-stop").disabled = !active;
    document.getElementById("phase-sub").textContent = `${s.phase || "K26C READY"}  •  ${s.subtest || "—"}`;
    document.getElementById("ov-mods").textContent = `${s.completed_modules || 0}/${s.total_modules || 10} Mod · N=${s.stat_run_cur || 0}/${s.stat_run_total || 100}`;
    document.getElementById("ov-time").textContent = fmtTime(s.elapsed_sec || 0);
    const ov = Math.max(0, Math.min(100, s.overall_progress || 0));
    document.getElementById("ov-pct").textContent = `${ov}%`;
    document.getElementById("ov-bar").style.width = `${ov}%`;

    for (let i = 0; i < 10; ++i) {
      const id = i + 1;
      const ms = (s.mod_status || [])[i] ?? 0;
      const mp = (s.mod_progress || [])[i] ?? 0;
      const sum = (s.mod_summary || [])[i] || "Waiting...";
      document.getElementById(`mod-${id}`).className = "mod-item" + (ms === 1 ? " running" : ms === 2 ? " done" : ms === 4 ? " fail" : "");
      const badge = document.getElementById(`mbadge-${id}`);
      badge.className = "m-badge" + (ms === 1 ? " run" : ms === 2 ? " ok" : ms === 4 ? " err" : "");
      badge.textContent = ms === 1 ? "RUN" : ms === 2 ? "✓ OK" : ms === 3 ? "SKIP" : ms === 4 ? "ERR" : "WAIT";
      document.getElementById(`msum-${id}`).textContent = sum;
      document.getElementById(`mbar-${id}`).style.width = `${Math.max(0, Math.min(100, mp))}%`;
    }

    document.getElementById("k-bw").textContent = `${(s.bw_mbs || 0).toFixed(1)} MB/s`;
    document.getElementById("k-p50").textContent = `${Math.round(s.p50_ns || 0)} ns`;
    document.getElementById("k-p99").textContent = `${Math.round(s.p99_ns || 0)} ns`;
    document.getElementById("k-p9999").textContent = `${Math.round(s.p9999_ns || 0)} ns`;
    document.getElementById("k-max").textContent = `${Math.round(s.max_ns || 0)} ns`;
    const kRun = document.getElementById("k-nrun");
    if (kRun) kRun.textContent = `${s.stat_run_cur || 0} / ${s.stat_run_total || 100}`;
    const kMiss = document.getElementById("k-miss");
    if (kMiss) kMiss.textContent = `${(s.l1_miss || 0).toFixed(1)} / ${(s.l2_miss || 0).toFixed(1)} %`;

    for (let i = 0; i < 6; ++i) {
      const m = (s.core_mode || [])[i] ?? (i >= 4 ? 4 : 1);
      const load = Math.max(0, Math.min(100, (s.core_load || [])[i] ?? 0));
      const meta = MODE_META[m] || MODE_META[1];
      const bar = document.getElementById(`cbar-${i}`);
      const chip = document.getElementById(`cmode-${i}`);
      bar.style.width = `${load}%`;
      bar.style.background = meta.hex;
      document.getElementById(`ctxt-${i}`).textContent = `${load.toFixed(0)}%`;
      chip.textContent = meta.tag;
      chip.style.color = meta.hex;
      chip.style.borderColor = meta.hex;
      if (i < 4) {
        coreMeshes[i].material.color.setHex(meta.num);
        coreMeshes[i].material.emissive.setHex(meta.num);
        coreMeshes[i].material.emissiveIntensity = 0.14 + 0.45 * (load / 100);
      } else {
        const rm = r5Meshes[i - 4];
        rm.material.color.setHex(meta.num);
        rm.material.emissive.setHex(meta.num);
        rm.material.emissiveIntensity = (m === 0) ? 0.03 : (0.18 + 0.46 * (load / 100));
      }
    }

    const pw = s.power_w || 0;
    document.getElementById("k-pwr").textContent = `${pw.toFixed(2)} W`;
    document.getElementById("k-vi").textContent = `${(s.voltage_v || 0).toFixed(2)} V | ${(s.current_a || 0).toFixed(2)} A`;
    inaBox.material.emissiveIntensity = 0.25 + Math.min(0.6, pw / 10);
    if (pw > 0.01) { pwrHist.push(pw); if (pwrHist.length > 70) pwrHist.shift(); drawPwrSpark(); }
    const tl = s.temp_lpd || 0, tf = s.temp_fpd || 0, tp = s.temp_pl || 0;
    plTempC = tp || 27.0;
    document.getElementById("k-tlpd").textContent = `${tl.toFixed(1)} °C`;
    document.getElementById("k-tfpd").textContent = `${tf.toFixed(1)} °C`;
    document.getElementById("k-tpl").textContent = `${tp.toFixed(1)} °C`;
    document.getElementById("tbar-lpd").style.width = `${Math.max(0, Math.min(100, (tl - 20) / 65 * 100))}%`;
    document.getElementById("tbar-fpd").style.width = `${Math.max(0, Math.min(100, (tf - 20) / 65 * 100))}%`;
    document.getElementById("tbar-pl").style.width = `${Math.max(0, Math.min(100, (tp - 20) / 65 * 100))}%`;

    const tNorm = Math.max(0, Math.min(1, (tp - 24) / 50));
    plBase.material.color.setRGB(0.12 + 0.55 * tNorm, 0.23 - 0.10 * tNorm, 0.37 - 0.24 * tNorm);
    const ddrOn = !!(activePaths & ((1 << 5) | (1 << 6)));
    ddrMeshes.forEach(dm => dm.material.emissiveIntensity = ddrOn ? 0.32 : 0.0);
    ddrcMesh.material.emissiveIntensity = ddrOn ? 0.45 : 0.08;
    l2Mesh.material.emissiveIntensity = (activePaths & (1 << 3)) ? 0.58 : 0.10;
    cciMesh.material.emissiveIntensity = (activePaths & (1 << 4)) ? 0.62 : 0.08;
    ipMeshes.forEach(ip => ip.m.material.emissiveIntensity = (activePaths & ip.mask) ? 0.48 : 0.06);

    drawCcdf(s.hist_x || [], s.hist_y || []);
    drawArchDiff(s);
    drawRunDrift(s);

    const lines = (s.console_tail && s.console_tail.length) ? s.console_tail : (s.live_log || []).filter(Boolean);
    const key = lines.join("\n");
    if (key && key !== lastConsoleKey) {
      lastConsoleKey = key;
      const box = document.getElementById("console-log");
      box.innerHTML = lines.map(l => `<div>${escapeHtml(l)}</div>`).join("");
      box.scrollTop = box.scrollHeight;
    }
  }

  function escapeHtml(s) {
    return String(s).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
  }

  function drawPwrSpark() {
    const cv = document.getElementById("pwr-canvas");
    const ctx = cv.getContext("2d");
    const w = cv.width, h = cv.height;
    ctx.fillStyle = "#080d14"; ctx.fillRect(0, 0, w, h);
    if (pwrHist.length < 2) return;
    ctx.strokeStyle = "#10b981"; ctx.lineWidth = 1.6; ctx.beginPath();
    pwrHist.forEach((v, i) => {
      const px = (i / (pwrHist.length - 1)) * (w - 4) + 2;
      const py = h - 3 - Math.min(1, v / 10.0) * (h - 6);
      if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
    });
    ctx.stroke();
  }

  function drawCcdf(xs, ys) {
    const cv = document.getElementById("ccdf-canvas");
    const ctx = cv.getContext("2d");
    const w = cv.width, h = cv.height;
    ctx.fillStyle = "#080d14"; ctx.fillRect(0, 0, w, h);
    ctx.strokeStyle = "#182436"; ctx.lineWidth = 1;
    for (let g = 1; g < 6; ++g) {
      const gy = 10 + (h - 26) * (g / 6);
      ctx.beginPath(); ctx.moveTo(36, gy); ctx.lineTo(w - 10, gy); ctx.stroke();
    }
    ctx.fillStyle = "#64748b"; ctx.font = "9px monospace";
    ["10⁰", "10⁻²", "10⁻⁴", "10⁻⁶"].forEach((lbl, i) => ctx.fillText(lbl, 4, 14 + (h - 26) * (i / 3)));
    const pts = []; let maxX = 100;
    for (let i = 0; i < xs.length; ++i) {
      if (xs[i] > 0 || i === 0) {
        if (xs[i] > maxX) maxX = xs[i];
        pts.push([xs[i], Math.max(1e-6, Math.min(1, ys[i] || 1))]);
      }
    }
    if (pts.length < 2) {
      ctx.fillStyle = "#64748b"; ctx.font = "11px monospace";
      ctx.fillText("Waiting for latency histogram…", w / 2 - 95, h / 2);
      return;
    }
    ctx.beginPath();
    pts.forEach(([x, y], i) => {
      const px = 36 + (x / maxX) * (w - 46);
      const py = 10 + ((-Math.log10(y)) / 6.0) * (h - 26);
      if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
    });
    ctx.strokeStyle = "#22d3ee"; ctx.lineWidth = 2.2; ctx.stroke();
    ctx.lineTo(36 + (pts[pts.length - 1][0] / maxX) * (w - 46), h - 16);
    ctx.lineTo(36, h - 16); ctx.closePath();
    ctx.fillStyle = "rgba(34, 211, 238, 0.14)"; ctx.fill();
    ctx.fillStyle = "#94a3b8"; ctx.font = "9px monospace";
    ctx.fillText("0 ns", 36, h - 4);
    ctx.fillText(`${Math.round(maxX)} ns`, w - 58, h - 4);
  }

  function drawArchDiff(s) {
    const cv = document.getElementById("arch-diff-canvas");
    if (!cv) return;
    const ctx = cv.getContext("2d");
    const w = cv.width, h = cv.height;
    ctx.fillStyle = "#080d14"; ctx.fillRect(0, 0, w, h);
    const lbls = ["HPM0", "ACP64", "EL1p50", "EL1Max", "AMP", "R5F0", "RTOS", "HLS64"];
    const cols = ["#22d3ee", "#10b981", "#3b82f6", "#f43f5e", "#a78bfa", "#f59e0b", "#38bdf8", "#ec4899"];
    const mus = s.stat_arch_mean || [], sds = s.stat_arch_sd || [], mns = s.stat_arch_min || [], mxs = s.stat_arch_max || [];
    const tag = document.getElementById("arch-tag");
    if (tag) tag.textContent = `N=${s.stat_run_cur || 0}/${s.stat_run_total || 100} LOG ns`;
    const x0 = 56, bw = w - 146, lo = 1.0, hi = 5.0; // 10 ns .. 100 us
    ctx.strokeStyle = "#182436"; ctx.lineWidth = 1;
    ["10ns", "100ns", "1µs", "10µs", "100µs"].forEach((t, i) => {
      const gx = x0 + (i / 4) * bw;
      ctx.beginPath(); ctx.moveTo(gx, 4); ctx.lineTo(gx, h - 16); ctx.stroke();
      ctx.fillStyle = "#64748b"; ctx.font = "9px monospace";
      ctx.fillText(t, gx - 12, h - 4);
    });
    const rh = (h - 22) / 8;
    for (let i = 0; i < 8; ++i) {
      const ry = 4 + i * rh;
      ctx.fillStyle = "#cbd5e1"; ctx.font = "10px monospace";
      ctx.fillText(lbls[i], 6, ry + rh * 0.72);
      ctx.fillStyle = "#0e1624";
      ctx.fillRect(x0, ry + 2, bw, rh - 4);
      const mu = mus[i] || 0, sd = sds[i] || 0, mn = mns[i] || 0, mx = mxs[i] || 0;
      if (mu > 1) {
        const fm = Math.max(0.02, Math.min(1, (Math.log10(mu) - lo) / (hi - lo)));
        ctx.fillStyle = cols[i] + "cc";
        ctx.fillRect(x0, ry + 2.5, bw * fm, rh - 5);
        // Min..Max whisker
        if (mx >= mn && mn > 1) {
          const f0 = Math.max(0, Math.min(1, (Math.log10(mn) - lo) / (hi - lo)));
          const f1 = Math.max(0, Math.min(1, (Math.log10(mx) - lo) / (hi - lo)));
          ctx.strokeStyle = "#f43f5e"; ctx.lineWidth = 1.6;
          ctx.beginPath(); ctx.moveTo(x0 + bw * f0, ry + rh / 2); ctx.lineTo(x0 + bw * f1, ry + rh / 2); ctx.stroke();
          ctx.fillStyle = "#f43f5e";
          ctx.fillRect(x0 + bw * f1 - 1.5, ry + 2, 3, rh - 4);
        }
        // ±1σ white bar
        if (sd > 0.1) {
          const f0 = Math.max(0, Math.min(1, (Math.log10(Math.max(1, mu - sd)) - lo) / (hi - lo)));
          const f1 = Math.max(0, Math.min(1, (Math.log10(mu + sd) - lo) / (hi - lo)));
          ctx.strokeStyle = "#ffffff"; ctx.lineWidth = 2.4;
          ctx.beginPath(); ctx.moveTo(x0 + bw * f0, ry + rh / 2); ctx.lineTo(x0 + bw * f1, ry + rh / 2); ctx.stroke();
        }
        const cvPct = mu > 0 ? (100 * sd / mu) : 0;
        const txt = (mu >= 1000 ? (mu / 1000).toFixed(2) + "µs" : Math.round(mu) + "ns") + ` (${cvPct.toFixed(0)}%)`;
        ctx.fillStyle = cols[i]; ctx.font = "9.5px monospace";
        ctx.fillText(txt, x0 + bw + 5, ry + rh * 0.72);
      } else {
        ctx.fillStyle = "#475569"; ctx.font = "9.5px monospace";
        ctx.fillText("—", x0 + bw + 8, ry + rh * 0.72);
      }
    }
  }

  function drawRunDrift(s) {
    const cv = document.getElementById("run-drift-canvas");
    if (!cv) return;
    const ctx = cv.getContext("2d");
    const w = cv.width, h = cv.height;
    ctx.fillStyle = "#080d14"; ctx.fillRect(0, 0, w, h);
    const series = s.stat_series || [];
    const maxR = Math.max(2, s.stat_run_total || 100);
    const colors = ["#10b981", "#22d3ee", "#f43f5e", "#f59e0b"];
    const names = ["ACP64", "HPM0", "EL1Max", "R5FMax"];
    ctx.strokeStyle = "#182436"; ctx.lineWidth = 1;
    for (let g = 1; g < 4; ++g) {
      const gy = 6 + (h - 20) * (g / 4);
      ctx.beginPath(); ctx.moveTo(30, gy); ctx.lineTo(w - 8, gy); ctx.stroke();
    }
    ctx.fillStyle = "#64748b"; ctx.font = "8.5px monospace";
    ctx.fillText("100µ", 2, 12); ctx.fillText("1µ", 10, h * 0.5); ctx.fillText("10n", 8, h - 14);
    series.forEach((arr, tr) => {
      ctx.beginPath(); let started = false;
      for (let i = 0; i < Math.min(arr.length, maxR); ++i) {
        const v = arr[i];
        if (v > 1) {
          const px = 30 + (i / (maxR - 1)) * (w - 38);
          const lp = Math.max(1, Math.min(5, Math.log10(v)));
          const py = h - 14 - ((lp - 1) / 4) * (h - 20);
          if (!started) { ctx.moveTo(px, py); started = true; } else ctx.lineTo(px, py);
        }
      }
      if (started) { ctx.strokeStyle = colors[tr]; ctx.lineWidth = 1.6; ctx.stroke(); }
      ctx.fillStyle = colors[tr]; ctx.font = "8.5px monospace";
      ctx.fillText(names[tr], 34 + tr * 62, h - 3);
    });
  }

  let t = 0;
  const projVec = new THREE.Vector3();
  const tmpPt = new THREE.Vector3();
  const tmpNext = new THREE.Vector3();
  function animate() {
    requestAnimationFrame(animate);
    t += 0.016;
    if (autoOrbit && !dragging) {
      camYaw = 28 + Math.sin(t * 0.22) * 20;
      updateCamera();
    }
    // Spin K26C cooling fan proportional to PL die temperature
    fanGroup.rotation.y += 0.06 + Math.max(0, (plTempC - 24) * 0.005);
    maliMesh.material.emissiveIntensity = 0.24 + 0.09 * Math.sin(t * 3.0);

    conduits.forEach(c => {
      const on = !!(activePaths & (1 << c.bit));
      c.tube.material.opacity = on ? 0.80 : 0.11;
      c.capsules.forEach((cap, k) => {
        cap.visible = on;
        if (on) {
          const u = (t * c.speed * 0.55 + k * 0.25) % 1.0;
          c.curve.getPointAt(u, tmpPt);
          c.curve.getPointAt(Math.min(1.0, u + 0.02), tmpNext);
          cap.position.copy(tmpPt);
          const worldTarget = tmpNext.clone().applyMatrix4(gDie.matrixWorld);
          cap.lookAt(worldTarget);
          const s = 0.72 + 0.45 * Math.sin(u * Math.PI);
          cap.scale.set(s, s, s * 1.15);
        }
      });
    });

    renderer.render(scene, camera);

    if (showLabels) {
      const w = window.innerWidth, h = window.innerHeight;
      labelDefs.forEach(ld => {
        projVec.copy(ld.localPos).applyMatrix4(gDie.matrixWorld).project(camera);
        if (projVec.z < 1) {
          ld.el.style.left = `${(projVec.x * 0.5 + 0.5) * w}px`;
          ld.el.style.top = `${(-projVec.y * 0.5 + 0.5) * h}px`;
          ld.el.style.display = "block";
        } else {
          ld.el.style.display = "none";
        }
      });
    }
  }

  syncPathButtons();
  connectWs();
  animate();
})();
