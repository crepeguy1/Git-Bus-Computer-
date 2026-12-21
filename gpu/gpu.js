// Browse Git-backed video/CPU snapshots or follow the latest branch state live.
const THEMES = {
  green: { on: "#33ff66", off: "#07140b", glow: "rgba(51, 255, 102, 0.45)" },
  amber: { on: "#ffb000", off: "#170f02", glow: "rgba(255, 176, 0, 0.45)" },
  white: { on: "#f1f5f9", off: "#0b0f17", glow: "rgba(241, 245, 249, 0.35)" },
};

const canvas = document.getElementById("crt");
const ctx = canvas.getContext("2d");
const repoInput = document.getElementById("repoInput");
const branchInput = document.getElementById("branchInput");
const themeSelect = document.getElementById("themeSelect");
const refreshBtn = document.getElementById("refreshBtn");
const liveBtn = document.getElementById("liveBtn");
const commitSlider = document.getElementById("commitSlider");
const prevBtn = document.getElementById("prevBtn");
const nextBtn = document.getElementById("nextBtn");

let commits = [];
let selectedIdx = 0;
let liveTimer = null;
let viewRequestId = 0;
let lastVram = new Uint8Array(256);

// VRAM is a 64x32 one-bit image stored row-major, eight pixels per byte.
function renderVRAM(vram) {
  lastVram = vram;
  const theme = THEMES[themeSelect.value] || THEMES.green;
  const scale = 10;

  ctx.fillStyle = theme.off;
  ctx.fillRect(0, 0, canvas.width, canvas.height);

  ctx.fillStyle = theme.on;
  ctx.shadowColor = theme.glow;
  ctx.shadowBlur = 8;

  for (let y = 0; y < 32; y++) {
    for (let x = 0; x < 64; x++) {
      const byteIdx = y * 8 + (x >> 3);
      const mask = 0x80 >> (x & 7);
      if ((vram[byteIdx] & mask) !== 0) {
        ctx.fillRect(x * scale + 1, y * scale + 1, scale - 1.5, scale - 1.5);
      }
    }
  }
  ctx.shadowBlur = 0;
}

function renderCPU(cpuBytes) {
  // These offsets match the original 8-bit CPU binary layout, not the newer PC CPU.
  const view = new DataView(cpuBytes.buffer);
  const pc = view.getUint16(0x00, true);
  const sp = view.getUint16(0x02, true);
  const flags = view.getUint8(0x04);
  const status = view.getUint8(0x05);
  const cycles = view.getUint16(0x0E, true);

  const statusEl = document.getElementById("cpuStatus");
  if (status === 0x00) {
    statusEl.textContent = "RUNNING";
    statusEl.className = "status-pill status-run";
  } else if (status === 0x01) {
    statusEl.textContent = "HALTED";
    statusEl.className = "status-pill status-halt";
  } else {
    statusEl.textContent = "FAULT (0x" + status.toString(16).toUpperCase() + ")";
    statusEl.className = "status-pill status-fault";
  }

  const zFlag = (flags & 0x01) ? 1 : 0;
  const cFlag = (flags & 0x02) ? 1 : 0;

  const items = [
    ["PC", "0x" + pc.toString(16).padStart(4, "0").toUpperCase()],
    ["SP", "0x" + sp.toString(16).padStart(4, "0").toUpperCase()],
    ["FLAGS", "Z=" + zFlag + " C=" + cFlag],
    ["CYCLES", "#" + cycles],
  ];

  for (let i = 0; i < 8; i++) {
    const val = view.getUint8(0x06 + i);
    items.push(["R" + i, "0x" + val.toString(16).padStart(2, "0").toUpperCase() + " (" + val + ")"]);
  }

  const grid = document.getElementById("regGrid");
  grid.innerHTML = "";
  for (const [k, v] of items) {
    const box = document.createElement("div");
    box.className = "reg-box";
    const kSpan = document.createElement("span");
    kSpan.className = "reg-name";
    kSpan.textContent = k;
    const vSpan = document.createElement("span");
    vSpan.className = "reg-val";
    vSpan.textContent = v;
    box.appendChild(kSpan);
    box.appendChild(vSpan);
    grid.appendChild(box);
  }
}

async function fetchRawChip(repo, ref, filename) {
  const rawHost = ["raw", "githubusercontent", "com"].join(".");
  const url = "https://" + rawHost + "/" + repo + "/" + ref + "/" + filename + "?t=" + Date.now();
  const res = await fetch(url);
  if (!res.ok) throw new Error("Failed to fetch " + filename + " (" + res.status + ")");
  return new Uint8Array(await res.arrayBuffer());
}


async function loadCommitState(idx) {
  if (!commits.length) return;
  const requestId = ++viewRequestId;
  selectedIdx = Math.max(0, Math.min(commits.length - 1, idx));
  commitSlider.value = selectedIdx;

  const c = commits[selectedIdx];
  document.getElementById("commitMsg").textContent = c.commit.message.split("\n")[0];
  document.getElementById("commitSha").textContent = c.sha.slice(0, 7);
  document.getElementById("frameInfo").textContent = "Commit " + (selectedIdx + 1) + " / " + commits.length;

  document.querySelectorAll(".history-item").forEach((el, i) => {
    el.classList.toggle("selected", i === commits.length - 1 - selectedIdx);
  });

  const repo = repoInput.value.trim();
  try {
    const [vram, cpu] = await Promise.all([
      fetchRawChip(repo, c.sha, "vram.bin"),
      fetchRawChip(repo, c.sha, "cpu.bin"),
    ]);
    // Ignore slow responses from an older selection after the user has moved on.
    if (requestId !== viewRequestId) return;
    renderVRAM(vram);
    renderCPU(cpu);
  } catch (err) {
    if (requestId === viewRequestId) {
      document.getElementById("commitMsg").textContent = err.message;
    }
  }
}

async function loadLiveBranchState(onlyIfLive = false) {
  const requestId = ++viewRequestId;
  const repo = repoInput.value.trim();
  const branch = branchInput.value.trim();
  const branchRef = branch.startsWith("refs/") ? branch : "refs/heads/" + branch;
  const [vram, cpu] = await Promise.all([
    fetchRawChip(repo, branchRef, "vram.bin"),
    fetchRawChip(repo, branchRef, "cpu.bin"),
  ]);
  if (requestId !== viewRequestId || (onlyIfLive && !liveTimer)) return;
  renderVRAM(vram);
  renderCPU(cpu);
  document.getElementById("frameInfo").textContent = "Live branch state";
  document.getElementById("commitMsg").textContent = "Showing latest branch state";
  document.getElementById("commitSha").textContent = "LIVE";
}

function pauseLiveUpdates() {
  viewRequestId++;
  if (!liveTimer) return;
  clearInterval(liveTimer);
  liveTimer = null;
  liveBtn.textContent = "● LIVE: OFF";
  liveBtn.classList.remove("active");
}

async function syncHistory(jumpToLatest = true) {
  const requestId = viewRequestId;
  const repo = repoInput.value.trim();
  const branch = branchInput.value.trim();
  try {
    const apiHost = ["api", "github", "com"].join(".");
    const apiUrl = "https://" + apiHost + "/repos/" + repo + "/commits?sha=" + encodeURIComponent(branch) + "&per_page=50&t=" + Date.now();
    const res = await fetch(apiUrl);

    if (!res.ok) throw new Error("GitHub API error (" + res.status + ")");
    const data = await res.json();
    if (requestId !== viewRequestId) return;

    // GitHub returns newest-first; reverse for a chronological slider and omit setup noise.
    const valid = data.filter((c) => !c.commit.message.includes("#0000"));
    commits = valid.reverse();

    commitSlider.max = Math.max(0, commits.length - 1);
    document.getElementById("commitCount").textContent = commits.length + " commits";

    const listEl = document.getElementById("historyList");
    listEl.innerHTML = "";
    for (let revIdx = 0; revIdx < commits.length; revIdx++) {
      const actualIdx = commits.length - 1 - revIdx;
      const c = commits[actualIdx];
      const item = document.createElement("div");
      item.className = "history-item";
      item.dataset.idx = actualIdx;

      const titleSpan = document.createElement("span");
      titleSpan.style.cssText = "overflow:hidden;text-overflow:ellipsis;white-space:nowrap;";
      titleSpan.textContent = c.commit.message.split("\n")[0];

      const shaSpan = document.createElement("span");
      shaSpan.style.cssText = "color:var(--muted);flex-shrink:0;";
      shaSpan.textContent = c.sha.slice(0, 7);

      item.appendChild(titleSpan);
      item.appendChild(shaSpan);
      item.addEventListener("click", () => {
        pauseLiveUpdates();
        loadCommitState(actualIdx);
      });
      listEl.appendChild(item);
    }

    if (commits.length > 0) {
      await loadCommitState(jumpToLatest ? commits.length - 1 : selectedIdx);
    } else {
      await loadLiveBranchState();
    }
  } catch (err) {
    if (requestId !== viewRequestId) return;
    if (err.message.includes("GitHub API error (403)")) {
      document.getElementById("commitCount").textContent = "History API rate-limited";
      document.getElementById("historyList").innerHTML = "";
      try {
        await loadLiveBranchState();
      } catch (liveErr) {
        document.getElementById("commitMsg").textContent = liveErr.message;
      }
    } else {
      document.getElementById("commitMsg").textContent = err.message;
    }
  }
}

commitSlider.addEventListener("input", (e) => {
  pauseLiveUpdates();
  loadCommitState(Number(e.target.value));
});
prevBtn.addEventListener("click", () => {
  pauseLiveUpdates();
  loadCommitState(selectedIdx - 1);
});
nextBtn.addEventListener("click", () => {
  pauseLiveUpdates();
  loadCommitState(selectedIdx + 1);
});
refreshBtn.addEventListener("click", () => syncHistory(true));
themeSelect.addEventListener("change", () => renderVRAM(lastVram));

liveBtn.addEventListener("click", () => {
  if (liveTimer) {
    clearInterval(liveTimer);
    liveTimer = null;
    liveBtn.textContent = "● LIVE: OFF";
    liveBtn.classList.remove("active");
  } else {
    liveBtn.textContent = "● LIVE: ON (3s)";
    liveBtn.classList.add("active");
    liveTimer = setInterval(() => {
      loadLiveBranchState(true).catch((err) => {
        document.getElementById("commitMsg").textContent = err.message;
      });
    }, 3000);
    loadLiveBranchState(true).catch((err) => {
      document.getElementById("commitMsg").textContent = err.message;
    });
  }
});

if (new URLSearchParams(window.location.search).get("live") === "1") {
  liveBtn.click();
}

syncHistory(true);
