const HERO_ART = {
  ok: `<svg width="96" height="96" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="9.5"/><path d="m8.2 12.3 2.5 2.5 5.2-5.4"/></svg>`,
  running: `<svg width="94" height="94" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><path d="M21 12a9 9 0 1 1-6.22-8.56"/></svg>`,
  warn: `<svg width="96" height="96" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="9.5"/><line x1="12" y1="8" x2="12" y2="12.5"/><line x1="12" y1="16" x2="12.01" y2="16"/></svg>`,
  error: `<svg width="96" height="96" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="9.5"/><line x1="15" y1="9" x2="9" y2="15"/><line x1="9" y1="9" x2="15" y2="15"/></svg>`
};

const i18n = {
  zh: {
    pageTitle: "伪回锁",
    appTitle: "伪回锁",
    currentSlot: "当前槽位",
    targetSlot: "备用槽位",
    badgeNormal: "正常",
    badgeNeedFlash: "需刷写",
    badgeNeedUpdate: "有更新",
    badgeNotInit: "未安装",
    badgeRunning: "更新中",
    badgeDone: "已完成",
    badgeError: "异常",
    heroNormalTitle: "运行正常",
    heroNormalSub: "引导与当前模块一致",
    heroOtaTitle: "等待刷写",
    heroOtaSub: "系统更新已完成，等待执行后续操作",
    heroBdsTitle: "引导可升级",
    heroBdsSub: "引导程序与模块版本不一致",
    heroNoBootTitle: "尚未初始化",
    heroNoBootSub: "未找到 persist 内 boot.efi，请全新安装模块",
    heroRunningTitle: "正在更新",
    heroRunningSub: "请勿退出或重启设备",
    heroDoneOtaTitle: "更新完成",
    heroDoneOtaSub: "请返回系统更新页面重启",
    heroDoneBdsTitle: "升级完成",
    heroDoneBdsSub: "引导已更新，可以重启了",
    heroDoneDebugTitle: "模拟完成",
    heroDoneDebugSub: "未写入任何系统分区",
    heroWarnTitle: "部分完成",
    heroErrorTitle: "更新失败",
    flashEntryTitle: "更新伪回锁",
    flashEntrySub: "点击展开更新选项",
    flashEntrySubDebug: "模拟测试已开启，点击展开选项",
    tagNeedFlash: "需刷写",
    tagNeedUpdate: "有更新",
    tagDebug: "模拟",
    lblModVer: "模块版本",
    lblBdsState: "引导版本",
    lblOtaState: "槽位状态",
    lblDeviceModel: "设备型号",
    lblOsVer: "系统版本",
    lblKernelVer: "内核版本",
    valBdsLatest: "已是最新",
    valBdsOutdated: "版本不一致（可升级）",
    valBdsUnknown: "未检测",
    valOtaSame: "一致",
    valOtaPending: "新槽位已更新（待刷写）",
    valOtaUnknown: "未检测",
    optOtaTitle: "OTA 后重启之前",
    optOtaSub: "提取新槽位 ABL 补丁写入 persist 内 boot.efi 并更新引导，若新版无漏洞则将旧 ABL 刷入新槽位（系统更新后重启前务必刷写）",
    optOtaSubDebug: "模拟测试：提取新槽位 ABL 并输出补丁到 tmp/efisp，不写入任何分区",
    optBdsTitle: "仅升级伪回锁引导程序",
    optBdsSub: "仅更新 efisp 分区的 BDS 引导与工具配置，不动 ABL 分区与 persist 内 boot.efi",
    nextStep: "下一步",
    choiceTagRec: "推荐",
    choiceTagUpdate: "有更新",
    confirmOtaTitle: "确认 OTA 后更新",
    confirmOtaDesc: "将提取新槽位的 ABL 打补丁写入 persist 内 boot.efi，并更新 efisp 分区的 BDS 引导；若新版本已封堵漏洞，会把当前旧 ABL 刷入新槽位以保留伪回锁。",
    confirmDebugTitle: "确认运行模拟测试",
    confirmDebugDesc: "仅提取并修补新槽位的 ABL 到模块 tmp/efisp 目录以验证流程，不会修改任何真实分区。",
    confirmBdsTitle: "确认升级引导程序",
    confirmBdsDesc: "仅将模块内置的新版 BDS.efi 刷入 efisp 分区，并同步工具目录与 ENTRIES.CFG；不会改动两槽位 ABL 分区与 persist 内 boot.efi。",
    otaAckLabel: "我已完成系统更新，且尚未重启",
    cancel: "取消",
    startFlash: "开始更新",
    startUpgrade: "开始升级",
    startSim: "开始模拟",
    done: "完成",
    close: "关闭",
    copy: "复制",
    clear: "清空",
    logSheetTitle: "运行日志",
    logEmpty: "暂无执行记录",
    logPillIdle: "就绪",
    logPillRunning: "正在更新 · 请勿重启",
    logPillDone: "更新完成",
    logPillWarn: "部分完成",
    logPillError: "执行失败",
    logTipOtaOk: "更新已完成，请返回「系统更新」页面点击重启。",
    logTipBdsOk: "引导程序已更新，现在可以重启系统。",
    logTipDebugOk: "模拟测试已完成，未对真实分区做任何修改。",
    logTipWarn: "新槽位已处理，但引导区写入异常，请先检查上方日志后再决定是否重启。",
    logTipError: "更新未完成，请勿直接重启，先检查上方日志排查原因。",
    settingsSheetTitle: "设置",
    lblTheme: "外观",
    themeAuto: "自动",
    themeLight: "浅色",
    themeDark: "深色",
    lblLang: "语言",
    lblUpdateEfisp: "OTA 时同步更新引导区",
    subUpdateEfisp: "默认开启，同时更新 persist 内 boot.efi 与 BDS",
    subUpdateEfispDisabled: "模拟测试模式下自动验证引导区",
    lblDebugMode: "模拟测试模式",
    subDebugMode: "不写入真实分区，仅验证流程",
    lblPreviewSim: "预览状态切换（仅浏览器预览可见）",
    lblPreviewScene: "模拟状态",
    simNormal: "正常",
    simOta: "待OTA",
    simBds: "有更新",
    toastRunning: "已有任务正在运行",
    toastTaskStarting: "正在启动任务...",
    toastTaskInProgress: "任务进行中，请勿退出或重启",
    logStarting: "正在启动任务...",
    toastStartFlash: "已开始更新",
    toastStartDebug: "已开始模拟测试",
    toastStartBds: "已开始升级引导程序",
    toastFlashDone: "更新完成，请返回系统更新页面重启",
    toastDebugDone: "模拟测试完成",
    toastBdsDone: "升级完成，现在可以重启系统",
    toastBlWarn: "槽位已处理，但引导区异常，请查看日志",
    toastFailed: "更新失败，请勿直接重启",
    toastStartError: "启动失败",
    toastLogBusy: "任务运行中，暂不可清空",
    toastLogCleared: "日志已清空",
    toastCopied: "已复制日志",
    toastCopyFail: "复制失败",
    toastRefreshed: "已刷新状态",
    toastSessionInitFailed: "状态初始化失败",
    toastDeviceInfoFailed: "读取设备信息失败"
  },
  en: {
    pageTitle: "Fake BL",
    appTitle: "Fake BL",
    currentSlot: "Active Slot",
    targetSlot: "Inactive Slot",
    badgeNormal: "OK",
    badgeNeedFlash: "Action Needed",
    badgeNeedUpdate: "Update",
    badgeNotInit: "Not Setup",
    badgeRunning: "Updating",
    badgeDone: "Done",
    badgeError: "Error",
    heroNormalTitle: "Working",
    heroNormalSub: "Bootloader matches module",
    heroOtaTitle: "Update Needed",
    heroOtaSub: "System update complete — waiting for follow-up",
    heroBdsTitle: "Update Ready",
    heroBdsSub: "Installed BDS differs from module",
    heroNoBootTitle: "Not Initialized",
    heroNoBootSub: "boot.efi on persist missing; reinstall module",
    heroRunningTitle: "Updating",
    heroRunningSub: "Do not exit or reboot",
    heroDoneOtaTitle: "Update Complete",
    heroDoneOtaSub: "Return to System Update to reboot",
    heroDoneBdsTitle: "Upgrade Complete",
    heroDoneBdsSub: "Bootloader updated, ready to reboot",
    heroDoneDebugTitle: "Dry Run Done",
    heroDoneDebugSub: "No real partition was modified",
    heroWarnTitle: "Warning",
    heroErrorTitle: "Failed",
    flashEntryTitle: "Update Fake BL",
    flashEntrySub: "Tap to expand update options",
    flashEntrySubDebug: "Dry-run enabled · tap to expand",
    tagNeedFlash: "Action Needed",
    tagNeedUpdate: "Update",
    tagDebug: "Dry Run",
    lblModVer: "Module Version",
    lblBdsState: "Bootloader",
    lblOtaState: "Slot State",
    lblDeviceModel: "Device",
    lblOsVer: "OS Build",
    lblKernelVer: "Kernel",
    valBdsLatest: "Up to date",
    valBdsOutdated: "Outdated (update available)",
    valBdsUnknown: "Unknown",
    valOtaSame: "Matched",
    valOtaPending: "New slot updated (pending)",
    valOtaUnknown: "Unknown",
    optOtaTitle: "After OTA (Before Reboot)",
    optOtaSub: "Patch new slot ABL into boot.efi on persist & update BDS; flash old ABL to new slot if GBL is patched (must flash after system update before reboot)",
    optOtaSubDebug: "Dry-run: extract & patch new slot ABL into tmp/efisp without writing partitions",
    optBdsTitle: "Upgrade Bootloader Only",
    optBdsSub: "Refresh BDS.efi on efisp and tools/config without touching ABL or boot.efi on persist",
    nextStep: "Next",
    choiceTagRec: "Recommended",
    choiceTagUpdate: "Update",
    confirmOtaTitle: "Confirm Post-OTA Update",
    confirmOtaDesc: "Extracts and patches the new slot ABL into boot.efi on persist, updates BDS on efisp, and flashes the current old ABL to the new slot if GBL is patched.",
    confirmDebugTitle: "Confirm Dry-Run Test",
    confirmDebugDesc: "Extracts and patches the new slot ABL into module tmp/efisp only. No real partition will be modified.",
    confirmBdsTitle: "Confirm Bootloader Upgrade",
    confirmBdsDesc: "Flashes bundled BDS.efi to efisp and updates tools and ENTRIES.CFG. Both ABL partitions and boot.efi on persist stay untouched.",
    otaAckLabel: "System OTA finished and I have not rebooted yet",
    cancel: "Cancel",
    startFlash: "Update Now",
    startUpgrade: "Upgrade",
    startSim: "Run Test",
    done: "Done",
    close: "Close",
    copy: "Copy",
    clear: "Clear",
    logSheetTitle: "Execution Log",
    logEmpty: "No log entries yet",
    logPillIdle: "Idle",
    logPillRunning: "Updating · Do not reboot",
    logPillDone: "Completed",
    logPillWarn: "Completed with Warning",
    logPillError: "Failed",
    logTipOtaOk: "Update complete. Return to the System Update screen and tap Reboot.",
    logTipBdsOk: "Bootloader updated. You may reboot your device now.",
    logTipDebugOk: "Dry-run finished. No real partition was touched.",
    logTipWarn: "New slot updated, but efisp failed. Inspect the log before rebooting.",
    logTipError: "Update did not complete. Do NOT reboot yet — check the log above first.",
    settingsSheetTitle: "Settings",
    lblTheme: "Theme",
    themeAuto: "Auto",
    themeLight: "Light",
    themeDark: "Dark",
    lblLang: "Language",
    lblUpdateEfisp: "Update efisp During OTA",
    subUpdateEfisp: "Recommended on; updates boot.efi on persist and BDS",
    subUpdateEfispDisabled: "Automatically simulated in dry-run mode",
    lblDebugMode: "Dry-Run Simulation",
    subDebugMode: "Verify workflow without writing partitions",
    lblPreviewSim: "Preview State (Browser Only)",
    lblPreviewScene: "Scene",
    simNormal: "OK",
    simOta: "OTA",
    simBds: "Update",
    toastRunning: "A task is already running",
    toastTaskStarting: "Starting task...",
    toastTaskInProgress: "Task in progress. Do not exit or reboot.",
    logStarting: "Starting task...",
    toastStartFlash: "Update started",
    toastStartDebug: "Simulation started",
    toastStartBds: "Bootloader upgrade started",
    toastFlashDone: "Done — return to System Update to reboot",
    toastDebugDone: "Simulation finished",
    toastBdsDone: "Upgraded — you may reboot now",
    toastBlWarn: "Slot synced, but efisp failed. Check log.",
    toastFailed: "Update failed — do not reboot yet",
    toastStartError: "Failed to start",
    toastLogBusy: "Cannot clear while running",
    toastLogCleared: "Log cleared",
    toastCopied: "Log copied",
    toastCopyFail: "Copy failed",
    toastRefreshed: "Status refreshed",
    toastSessionInitFailed: "Failed to initialize status",
    toastDeviceInfoFailed: "Failed to read device information"
  }
};

const state = {
  lang: "zh",
  manualLang: false,
  theme: "auto",
  hasBridge: false,
  previewScene: "normal",
  previewTimers: [],
  moduleDir: "",
  moduleInfo: null,
  scriptPath: "",
  status: null,
  sysInfo: {},
  submenuOpen: false,
  selectedChoice: null,
  pendingChoice: null,
  lastActionType: "ota",
  taskStartedInSession: false,
  pollTimer: null,
  toastTimer: null,
  prevStatusRaw: ""
};

const $ = (id) => document.getElementById(id);

const el = {
  pageTitle: $("pageTitle"),
  appTitle: $("appTitle"),
  openLogTopBtn: $("openLogTopBtn"),
  logRunningDot: $("logRunningDot"),
  refreshBtn: $("refreshBtn"),
  openSettingsTopBtn: $("openSettingsTopBtn"),
  heroCard: $("heroCard"),
  heroBadge: $("heroBadge"),
  heroTitle: $("heroTitle"),
  heroSub: $("heroSub"),
  heroArt: $("heroArt"),
  currentSlot: $("currentSlot"),
  targetSlot: $("targetSlot"),
  lblCurrentSlot: $("lblCurrentSlot"),
  lblTargetSlot: $("lblTargetSlot"),
  flashEntryBtn: $("flashEntryBtn"),
  flashEntryTitle: $("flashEntryTitle"),
  flashEntrySub: $("flashEntrySub"),
  flashEntryTag: $("flashEntryTag"),
  flashSubmenu: $("flashSubmenu"),
  optOtaBtn: $("optOtaBtn"),
  optOtaTitle: $("optOtaTitle"),
  optOtaSub: $("optOtaSub"),
  optOtaTag: $("optOtaTag"),
  optBdsBtn: $("optBdsBtn"),
  optBdsTitle: $("optBdsTitle"),
  optBdsSub: $("optBdsSub"),
  optBdsTag: $("optBdsTag"),
  submenuNextWrap: $("submenuNextWrap"),
  submenuNextBtn: $("submenuNextBtn"),
  lblModVer: $("lblModVer"),
  valModVer: $("valModVer"),
  lblBdsState: $("lblBdsState"),
  valBdsState: $("valBdsState"),
  lblOtaState: $("lblOtaState"),
  valOtaState: $("valOtaState"),
  lblDeviceModel: $("lblDeviceModel"),
  valDeviceModel: $("valDeviceModel"),
  lblOsVer: $("lblOsVer"),
  valOsVer: $("valOsVer"),
  lblKernelVer: $("lblKernelVer"),
  valKernelVer: $("valKernelVer"),
  confirmModal: $("confirmModal"),
  confirmModalTitle: $("confirmModalTitle"),
  confirmModalDesc: $("confirmModalDesc"),
  otaAckRow: $("otaAckRow"),
  otaAckCheckbox: $("otaAckCheckbox"),
  otaAckLabel: $("otaAckLabel"),
  cancelFlashBtn: $("cancelFlashBtn"),
  startFlashBtn: $("startFlashBtn"),
  logSheet: $("logSheet"),
  logSheetTitle: $("logSheetTitle"),
  copyLogBtn: $("copyLogBtn"),
  clearLogBtn: $("clearLogBtn"),
  closeLogBtn: $("closeLogBtn"),
  logStatusPill: $("logStatusPill"),
  logStatusText: $("logStatusText"),
  logOutput: $("logOutput"),
  logTip: $("logTip"),
  settingsSheet: $("settingsSheet"),
  settingsSheetTitle: $("settingsSheetTitle"),
  closeSettingsBtn: $("closeSettingsBtn"),
  lblTheme: $("lblTheme"),
  themeAutoBtn: $("themeAutoBtn"),
  themeLightBtn: $("themeLightBtn"),
  themeDarkBtn: $("themeDarkBtn"),
  lblLang: $("lblLang"),
  updateEfispRow: $("updateEfispRow"),
  updateEfispCheckbox: $("updateEfispCheckbox"),
  lblUpdateEfisp: $("lblUpdateEfisp"),
  subUpdateEfisp: $("subUpdateEfisp"),
  debugModeCheckbox: $("debugModeCheckbox"),
  lblDebugMode: $("lblDebugMode"),
  subDebugMode: $("subDebugMode"),
  previewSimSection: $("previewSimSection"),
  lblPreviewSim: $("lblPreviewSim"),
  lblPreviewScene: $("lblPreviewScene"),
  simNormalBtn: $("simNormalBtn"),
  simOtaBtn: $("simOtaBtn"),
  simBdsBtn: $("simBdsBtn"),
  toast: $("toast")
};

function t() {
  return i18n[state.lang];
}

function formatSlotLetter(slot) {
  if (slot === "_a") return "A";
  if (slot === "_b") return "B";
  return slot || "--";
}

function getKsuBridge() {
  return globalThis.ksu || window.ksu || null;
}

function shellQuote(value) {
  return `'${String(value).replace(/'/g, `'\\''`)}'`;
}

function showToast(message, duration = 2300) {
  if (!el.toast) {
    getKsuBridge()?.toast?.(message);
    return;
  }
  clearTimeout(state.toastTimer);
  el.toast.textContent = message;
  el.toast.classList.remove("hidden");
  el.toast.classList.toggle("is-running", duration === 0);
  if (duration > 0) {
    state.toastTimer = setTimeout(() => {
      el.toast.classList.add("hidden");
      el.toast.classList.remove("is-running");
    }, duration);
  }
}

function hideToast() {
  clearTimeout(state.toastTimer);
  el.toast.classList.add("hidden");
  el.toast.classList.remove("is-running");
}

function extractStdout(raw) {
  if (raw == null) return "";
  if (typeof raw === "string") {
    try {
      const obj = JSON.parse(raw);
      if (typeof obj?.stdout === "string") return obj.stdout;
      if (typeof obj?.out === "string") return obj.out;
    } catch {}
    return raw;
  }
  if (typeof raw?.stdout === "string") return raw.stdout;
  if (typeof raw?.out === "string") return raw.out;
  return String(raw);
}

function exec(command) {
  const bridge = getKsuBridge();
  if (!bridge?.exec) return "";
  return extractStdout(bridge.exec(command)).replace(/\t/g, "\n");
}

function detectModuleDir() {
  const bridge = getKsuBridge();
  if (!bridge) return null;
  if (bridge.moduleInfo) {
    const raw = bridge.moduleInfo();
    const info = typeof raw === "string" ? JSON.parse(raw) : raw;
    if (info && typeof info === "object") state.moduleInfo = info;
    if (info?.moduleDir) return info.moduleDir;
  }
  const found = extractStdout(
    bridge.exec(
      'for d in /data/adb/modules/*/; do [ -f "${d}bin/bl_flasher.sh" ] && printf "%s" "${d%/}" && break; done'
    )
  ).trim();
  return found || null;
}

function runScript(action, arg) {
  const parts = [`MODDIR=${shellQuote(state.moduleDir)}`, "sh", shellQuote(state.scriptPath), action];
  if (arg) parts.push(shellQuote(arg));
  return exec(parts.join(" "));
}

function parseKeyValue(output) {
  const info = {};
  for (const line of output.split(/\r?\n/)) {
    if (!line) continue;
    const eq = line.indexOf("=");
    if (eq > 0) info[line.slice(0, eq)] = line.slice(eq + 1);
  }
  return info;
}

function readSystemInfo() {
  if (!state.hasBridge) {
    loadPreviewScene(state.previewScene);
    return;
  }
  const moduleInfo = state.moduleInfo || {};
  let moduleVersion = moduleInfo.version || "";
  let moduleCode = moduleInfo.versionCode ? String(moduleInfo.versionCode) : "";
  try {
    const modDir = shellQuote(state.moduleDir);
    const moduleProp = parseKeyValue(exec(`cat ${modDir}/module.prop 2>/dev/null`));
    moduleVersion = moduleProp.version || moduleVersion;
    moduleCode = moduleProp.versionCode || moduleCode;
    const cmd = [
      `MODDIR=${modDir}`,
      'MODEL=$(getprop ro.product.model 2>/dev/null)',
      'PROD=$(getprop ro.product.name 2>/dev/null)',
      'OS_VER=$(getprop ro.build.version.incremental 2>/dev/null)',
      'KERNEL=$(uname -r 2>/dev/null)',
      'HAS_BOOT=0; [ -f /mnt/vendor/persist/efisp/boot.efi ] && HAS_BOOT=1',
      'ABL_SAME=unknown',
      'if [ -b /dev/block/by-name/abl_a ] && [ -b /dev/block/by-name/abl_b ]; then cmp -s /dev/block/by-name/abl_a /dev/block/by-name/abl_b && ABL_SAME=1 || ABL_SAME=0; fi',
      'BDS_MATCH=unknown',
      'if [ -f "$MODDIR/BDS.efi" ] && [ -b /dev/block/by-name/efisp ]; then SZ=$(wc -c < "$MODDIR/BDS.efi" | tr -d "[:space:]"); if [ -n "$SZ" ] && [ "$SZ" -gt 0 ]; then BLK=$(( (SZ + 4095) / 4096 )); H1=$(sha256sum "$MODDIR/BDS.efi" 2>/dev/null | cut -d" " -f1); H2=$(dd if=/dev/block/by-name/efisp bs=4096 count="$BLK" 2>/dev/null | head -c "$SZ" | sha256sum 2>/dev/null | cut -d" " -f1); [ -n "$H1" ] && [ "$H1" = "$H2" ] && BDS_MATCH=1 || BDS_MATCH=0; fi; fi',
      'printf "MODEL=%s\\tPROD=%s\\tOS_VER=%s\\tKERNEL=%s\\tHAS_BOOT=%s\\tABL_SAME=%s\\tBDS_MATCH=%s" "$MODEL" "$PROD" "$OS_VER" "$KERNEL" "$HAS_BOOT" "$ABL_SAME" "$BDS_MATCH"'
    ].join("; ");
    state.sysInfo = {
      ...parseKeyValue(exec(cmd)),
      MOD_VER: moduleVersion,
      MOD_CODE: moduleCode
    };
  } catch (err) {
    state.sysInfo = {
      MOD_VER: moduleVersion,
      MOD_CODE: moduleCode
    };
    showToast(`${t().toastDeviceInfoFailed}: ${err.message}`);
  }
}

function loadPreviewScene(scene) {
  state.previewScene = scene;
  document.querySelectorAll("[data-sim-val]").forEach((btn) => {
    btn.classList.toggle("active", btn.dataset.simVal === scene);
  });
  state.status = {
    CURRENT_SLOT: "_a",
    TARGET_SLOT: "_b",
    RUNNING: "0",
    STATE: "idle",
    MESSAGE: ""
  };
  state.sysInfo = {
    MOD_VER: "6.1",
    MOD_CODE: "13",
    MODEL: "OnePlus 15",
    PROD: "PLK110",
    OS_VER: "PLK110_16.0.0.402",
    KERNEL: "6.12.69-android16-6-g5fd3960",
    HAS_BOOT: "1",
    ABL_SAME: scene === "ota" ? "0" : "1",
    BDS_MATCH: scene === "bds" ? "0" : "1"
  };
}

function applyTheme(mode) {
  state.theme = mode;
  if (mode === "light" || mode === "dark") {
    document.documentElement.setAttribute("data-theme", mode);
  } else {
    document.documentElement.removeAttribute("data-theme");
  }
  document.querySelectorAll("[data-theme-val]").forEach((btn) => {
    btn.classList.toggle("active", btn.dataset.themeVal === mode);
  });
}

function renderHero() {
  const dict = t();
  const s = state.status || {};
  const info = state.sysInfo || {};
  const running = s.RUNNING === "1";
  const st = running ? "running" : (s.STATE || "idle");

  const otaPending = info.HAS_BOOT === "1" && info.ABL_SAME === "0";
  const bdsOutdated = info.HAS_BOOT === "1" && info.BDS_MATCH === "0";

  let tone = "";
  let badge = dict.badgeNormal;
  let title = dict.heroNormalTitle;
  let sub = dict.heroNormalSub;
  let art = HERO_ART.ok;

  if (running) {
    tone = "tone-info is-running";
    badge = dict.badgeRunning;
    title = dict.heroRunningTitle;
    sub = dict.heroRunningSub;
    art = HERO_ART.running;
  } else if (st === "error") {
    tone = "tone-error";
    badge = dict.badgeError;
    title = dict.heroErrorTitle;
    sub = s.MESSAGE || dict.toastFailed;
    art = HERO_ART.error;
  } else if (st === "warning") {
    tone = "tone-warn";
    badge = dict.badgeNeedFlash;
    title = dict.heroWarnTitle;
    sub = s.MESSAGE || dict.toastBlWarn;
    art = HERO_ART.warn;
  } else if (info.HAS_BOOT === "0") {
    tone = "tone-warn";
    badge = dict.badgeNotInit;
    title = dict.heroNoBootTitle;
    sub = dict.heroNoBootSub;
    art = HERO_ART.warn;
  } else if (otaPending) {
    tone = "tone-warn";
    badge = dict.badgeNeedFlash;
    title = dict.heroOtaTitle;
    sub = dict.heroOtaSub;
    art = HERO_ART.warn;
  } else if (bdsOutdated) {
    tone = "tone-warn";
    badge = dict.badgeNeedUpdate;
    title = dict.heroBdsTitle;
    sub = dict.heroBdsSub;
    art = HERO_ART.warn;
  } else if (st === "success") {
    tone = "";
    badge = dict.badgeDone;
    if (state.lastActionType === "bds") {
      title = dict.heroDoneBdsTitle;
      sub = dict.heroDoneBdsSub;
    } else if (state.lastActionType === "debug") {
      title = dict.heroDoneDebugTitle;
      sub = dict.heroDoneDebugSub;
    } else {
      title = dict.heroDoneOtaTitle;
      sub = dict.heroDoneOtaSub;
    }
    art = HERO_ART.ok;
  }

  el.heroCard.className = `hero-card ${tone}`.trim();
  el.heroBadge.textContent = badge;
  el.heroTitle.textContent = title;
  el.heroSub.textContent = sub;
  el.heroArt.innerHTML = art;
}

function renderSystemInfo() {
  const dict = t();
  const info = state.sysInfo || {};

  if (info.MOD_VER) {
    const ver = /^v/i.test(info.MOD_VER) ? info.MOD_VER : `v${info.MOD_VER}`;
    el.valModVer.textContent = info.MOD_CODE ? `${ver} (${info.MOD_CODE})` : ver;
  } else {
    el.valModVer.textContent = "--";
  }

  el.valBdsState.className = "info-value";
  if (info.BDS_MATCH === "1") {
    el.valBdsState.textContent = dict.valBdsLatest;
    el.valBdsState.classList.add("is-ok");
  } else if (info.BDS_MATCH === "0") {
    el.valBdsState.textContent = dict.valBdsOutdated;
    el.valBdsState.classList.add("is-warn");
  } else {
    el.valBdsState.textContent = dict.valBdsUnknown;
  }

  el.valOtaState.className = "info-value";
  if (info.ABL_SAME === "1") {
    el.valOtaState.textContent = dict.valOtaSame;
    el.valOtaState.classList.add("is-ok");
  } else if (info.ABL_SAME === "0") {
    el.valOtaState.textContent = dict.valOtaPending;
    el.valOtaState.classList.add("is-warn");
  } else {
    el.valOtaState.textContent = dict.valOtaUnknown;
  }

  if (info.MODEL && info.PROD && info.MODEL !== info.PROD) {
    el.valDeviceModel.textContent = `${info.MODEL} (${info.PROD})`;
  } else {
    el.valDeviceModel.textContent = info.MODEL || info.PROD || "--";
  }

  el.valOsVer.textContent = info.OS_VER || "--";
  el.valKernelVer.textContent = info.KERNEL || "--";
}

function syncEntryAndOptions() {
  const dict = t();
  const isDebug = el.debugModeCheckbox.checked;
  const info = state.sysInfo || {};
  const otaPending = info.HAS_BOOT === "1" && info.ABL_SAME === "0";
  const bdsOutdated = info.HAS_BOOT === "1" && info.BDS_MATCH === "0";

  el.updateEfispCheckbox.disabled = isDebug;
  el.updateEfispRow.classList.toggle("is-disabled", isDebug);
  el.subUpdateEfisp.textContent = isDebug ? dict.subUpdateEfispDisabled : dict.subUpdateEfisp;

  el.flashEntrySub.textContent = isDebug ? dict.flashEntrySubDebug : dict.flashEntrySub;
  el.flashEntryTag.className = "item-tag hidden";

  if (isDebug) {
    el.flashEntryTag.textContent = dict.tagDebug;
    el.flashEntryTag.className = "item-tag is-blue";
  } else if (otaPending) {
    el.flashEntryTag.textContent = dict.tagNeedFlash;
    el.flashEntryTag.className = "item-tag";
  } else if (bdsOutdated) {
    el.flashEntryTag.textContent = dict.tagNeedUpdate;
    el.flashEntryTag.className = "item-tag";
  }

  el.optOtaSub.textContent = isDebug ? dict.optOtaSubDebug : dict.optOtaSub;
  el.optOtaTag.textContent = dict.choiceTagRec;
  el.optOtaTag.classList.toggle("hidden", !otaPending);

  el.optBdsTag.textContent = dict.choiceTagUpdate;
  el.optBdsTag.classList.toggle("hidden", !bdsOutdated);

  const isOtaSel = state.selectedChoice === "ota";
  const isBdsSel = state.selectedChoice === "bds";
  el.optOtaBtn.classList.toggle("selected", isOtaSel);
  el.optOtaBtn.setAttribute("aria-checked", isOtaSel ? "true" : "false");
  el.optBdsBtn.classList.toggle("selected", isBdsSel);
  el.optBdsBtn.setAttribute("aria-checked", isBdsSel ? "true" : "false");
  el.submenuNextWrap.classList.toggle("visible", Boolean(state.selectedChoice));
}

function selectSubOption(choice) {
  state.selectedChoice = state.selectedChoice === choice ? null : choice;
  syncEntryAndOptions();
}

function setSubmenuOpen(open) {
  state.submenuOpen = open;
  if (!open) state.selectedChoice = null;
  el.flashSubmenu.classList.toggle("open", open);
  el.flashEntryBtn.setAttribute("aria-expanded", open ? "true" : "false");
  syncEntryAndOptions();
}

function renderLogTip(st) {
  const dict = t();
  el.logTip.className = "log-tip hidden";
  if (st === "success") {
    el.logTip.className = "log-tip is-ok";
    if (state.lastActionType === "bds") {
      el.logTip.textContent = dict.logTipBdsOk;
    } else if (state.lastActionType === "debug") {
      el.logTip.textContent = dict.logTipDebugOk;
    } else {
      el.logTip.textContent = dict.logTipOtaOk;
    }
  } else if (st === "warning") {
    el.logTip.className = "log-tip is-warn";
    el.logTip.textContent = dict.logTipWarn;
  } else if (st === "error") {
    el.logTip.className = "log-tip is-err";
    el.logTip.textContent = dict.logTipError;
  }
}

function renderStatus(status) {
  state.status = status;
  const dict = t();
  const cur = status.CURRENT_SLOT || "--";
  const tar = status.TARGET_SLOT || "--";
  const running = status.RUNNING === "1";
  const st = running ? "running" : (status.STATE || "idle");

  el.currentSlot.textContent = formatSlotLetter(cur);
  el.targetSlot.textContent = formatSlotLetter(tar);
  el.logRunningDot.classList.toggle("hidden", !running);

  el.logStatusPill.className = "log-status-pill";
  if (running) {
    el.logStatusPill.classList.add("is-running");
    el.logStatusText.textContent = dict.logPillRunning;
  } else if (st === "success") {
    el.logStatusPill.classList.add("is-success");
    el.logStatusText.textContent = dict.logPillDone;
  } else if (st === "warning") {
    el.logStatusPill.classList.add("is-warn");
    el.logStatusText.textContent = dict.logPillWarn;
  } else if (st === "error") {
    el.logStatusPill.classList.add("is-error");
    el.logStatusText.textContent = dict.logPillError;
  } else {
    el.logStatusText.textContent = dict.logPillIdle;
  }

  renderLogTip(st);

  el.optOtaBtn.disabled = running;
  el.optBdsBtn.disabled = running;
  el.submenuNextBtn.disabled = running;
  el.clearLogBtn.disabled = running;

  renderHero();
  renderSystemInfo();
  syncEntryAndOptions();
}

function openConfirmModal(choice) {
  const dict = t();
  const isDebug = choice === "ota" && el.debugModeCheckbox.checked;
  state.pendingChoice = choice;
  el.otaAckCheckbox.checked = false;

  if (choice === "bds") {
    el.confirmModalTitle.textContent = dict.confirmBdsTitle;
    el.confirmModalDesc.textContent = dict.confirmBdsDesc;
    el.otaAckRow.classList.add("hidden");
    el.startFlashBtn.textContent = dict.startUpgrade;
    el.startFlashBtn.disabled = false;
  } else if (isDebug) {
    el.confirmModalTitle.textContent = dict.confirmDebugTitle;
    el.confirmModalDesc.textContent = dict.confirmDebugDesc;
    el.otaAckRow.classList.add("hidden");
    el.startFlashBtn.textContent = dict.startSim;
    el.startFlashBtn.disabled = false;
  } else {
    el.confirmModalTitle.textContent = dict.confirmOtaTitle;
    el.confirmModalDesc.textContent = dict.confirmOtaDesc;
    el.otaAckRow.classList.remove("hidden");
    el.startFlashBtn.textContent = dict.startFlash;
    el.startFlashBtn.disabled = true;
  }

  openSheet(el.confirmModal);
}

function applyLanguage(lang) {
  state.lang = lang === "en" ? "en" : "zh";
  const dict = t();
  document.documentElement.lang = state.lang === "zh" ? "zh-CN" : "en";

  document.querySelectorAll("[data-lang-val]").forEach((btn) => {
    btn.classList.toggle("active", btn.dataset.langVal === state.lang);
  });

  el.pageTitle.textContent = dict.pageTitle;
  el.appTitle.textContent = dict.appTitle;
  el.lblCurrentSlot.textContent = dict.currentSlot;
  el.lblTargetSlot.textContent = dict.targetSlot;
  el.flashEntryTitle.textContent = dict.flashEntryTitle;
  el.lblModVer.textContent = dict.lblModVer;
  el.lblBdsState.textContent = dict.lblBdsState;
  el.lblOtaState.textContent = dict.lblOtaState;
  el.lblDeviceModel.textContent = dict.lblDeviceModel;
  el.lblOsVer.textContent = dict.lblOsVer;
  el.lblKernelVer.textContent = dict.lblKernelVer;

  el.optOtaTitle.textContent = dict.optOtaTitle;
  el.optBdsTitle.textContent = dict.optBdsTitle;
  el.optBdsSub.textContent = dict.optBdsSub;
  el.submenuNextBtn.textContent = dict.nextStep;
  el.otaAckLabel.textContent = dict.otaAckLabel;
  el.cancelFlashBtn.textContent = dict.cancel;

  el.logSheetTitle.textContent = dict.logSheetTitle;
  el.copyLogBtn.textContent = dict.copy;
  el.clearLogBtn.textContent = dict.clear;
  el.closeLogBtn.textContent = dict.close;

  el.settingsSheetTitle.textContent = dict.settingsSheetTitle;
  el.closeSettingsBtn.textContent = dict.done;
  el.lblTheme.textContent = dict.lblTheme;
  el.themeAutoBtn.textContent = dict.themeAuto;
  el.themeLightBtn.textContent = dict.themeLight;
  el.themeDarkBtn.textContent = dict.themeDark;
  el.lblLang.textContent = dict.lblLang;
  el.lblUpdateEfisp.textContent = dict.lblUpdateEfisp;
  el.lblDebugMode.textContent = dict.lblDebugMode;
  el.subDebugMode.textContent = dict.subDebugMode;

  el.lblPreviewSim.textContent = dict.lblPreviewSim;
  el.lblPreviewScene.textContent = dict.lblPreviewScene;
  el.simNormalBtn.textContent = dict.simNormal;
  el.simOtaBtn.textContent = dict.simOta;
  el.simBdsBtn.textContent = dict.simBds;

  if (!state.hasBridge && !state.status) {
    loadPreviewScene(state.previewScene);
    el.logOutput.textContent = dict.logEmpty;
  }

  renderStatus(state.status || {});
}

function refreshStatus(force = false) {
  if (!state.hasBridge) return state.status;
  try {
    const raw = runScript("status");
    if (!force && raw === state.prevStatusRaw) return state.status;
    state.prevStatusRaw = raw;
    const parsed = parseKeyValue(raw);
    if (parsed.RUNNING === "1") {
      state.taskStartedInSession = true;
    } else if (parsed.STATE === "success" && !state.taskStartedInSession) {
      parsed.STATE = "idle";
      parsed.MESSAGE = "";
    }
    if (!state.manualLang && (parsed.USER_LANG === "en" || parsed.USER_LANG === "zh")) {
      if (parsed.USER_LANG !== state.lang) applyLanguage(parsed.USER_LANG);
    }
    renderStatus(parsed);
    return parsed;
  } catch (err) {
    renderStatus({ STATE: "error", MESSAGE: err.message });
    return null;
  }
}

function refreshLog() {
  if (!state.hasBridge) return;
  try {
    const log = runScript("tail", "200").trim();
    const atBottom =
      el.logOutput.scrollHeight - el.logOutput.scrollTop - el.logOutput.clientHeight < 40;
    el.logOutput.textContent = log || t().logEmpty;
    if (atBottom || state.status?.RUNNING === "1") {
      el.logOutput.scrollTop = el.logOutput.scrollHeight;
    }
  } catch (err) {
    el.logOutput.textContent = err.message;
  }
}

function openSheet(node) {
  node.classList.remove("hidden");
  node.setAttribute("aria-hidden", "false");
}

function closeSheet(node) {
  node.classList.add("hidden");
  node.setAttribute("aria-hidden", "true");
}

function openLogSheet() {
  refreshLog();
  openSheet(el.logSheet);
}

function clearPreviewTimers() {
  for (const id of state.previewTimers) clearTimeout(id);
  state.previewTimers = [];
}

function runPreviewSimulation(choice) {
  clearPreviewTimers();
  const isDebug = el.debugModeCheckbox.checked;
  const isEn = state.lang === "en";
  const now = () => new Date().toTimeString().slice(0, 8);

  const lines = choice === "bds"
    ? (isEn
      ? [
          `[${now()}] Checking persist mount... OK`,
          `[${now()}] Flashing BDS.efi to efisp partition...`,
          `[${now()}] Syncing efisp/tools and ENTRIES.CFG...`,
          `[${now()}] Bootloader upgrade completed.`
        ]
      : [
          `[${now()}] 检查 persist 挂载状态... 正常`,
          `[${now()}] 正在将 BDS.efi 刷入 efisp 分区...`,
          `[${now()}] 正在同步工具目录与 ENTRIES.CFG...`,
          `[${now()}] 引导程序与工具升级完成。`
        ])
    : (isEn
      ? [
          `[${now()}] Extracting LinuxLoader.efi from new slot ABL...`,
          `[${now()}] Patching ABL image${isDebug ? " (dry-run to tmp/efisp)" : " -> boot.efi on persist"}...`,
          isDebug
            ? `[${now()}] Dry-run finished. No partition was modified.`
            : `[${now()}] Flashing BDS.efi to efisp and preserving old ABL on new slot...`,
          isDebug ? null : `[${now()}] All done. Return to System Update to reboot.`
        ].filter(Boolean)
      : [
          `[${now()}] 正在从新槽位提取 ABL 中的 LinuxLoader.efi...`,
          `[${now()}] 正在修补镜像${isDebug ? "（模拟输出到 tmp/efisp）" : "并写入 persist 内 boot.efi"}...`,
          isDebug
            ? `[${now()}] 模拟测试完成，未写入任何分区。`
            : `[${now()}] 正在更新 efisp 分区 BDS 引导并将旧 ABL 刷入新槽位...`,
          isDebug ? null : `[${now()}] 全部完成，请返回「系统更新」页面点击重启。`
        ].filter(Boolean));

  el.logOutput.textContent = "";
  renderStatus({
    ...state.status,
    RUNNING: "1",
    STATE: "running",
    MESSAGE: isEn ? "Updating..." : "正在更新..."
  });
  openSheet(el.logSheet);

  lines.forEach((line, idx) => {
    const timer = setTimeout(() => {
      el.logOutput.textContent += (idx === 0 ? "" : "\n") + line;
      el.logOutput.scrollTop = el.logOutput.scrollHeight;
      if (idx === lines.length - 1) {
        if (choice === "bds") state.sysInfo.BDS_MATCH = "1";
        if (choice === "ota" && !isDebug) {
          state.sysInfo.ABL_SAME = "1";
          state.sysInfo.BDS_MATCH = "1";
        }
        renderStatus({
          ...state.status,
          RUNNING: "0",
          STATE: "success",
          MESSAGE: choice === "bds"
            ? t().toastBdsDone
            : (isDebug ? t().toastDebugDone : t().toastFlashDone)
        });
      }
    }, 420 * (idx + 1));
    state.previewTimers.push(timer);
  });
}

function recordActionType(type) {
  state.lastActionType = type;
  try { localStorage.setItem("bl_flasher_last_action", type); } catch {}
}

function executeSelectedFlash() {
  const choice = state.pendingChoice;
  state.pendingChoice = null;
  closeSheet(el.confirmModal);
  if (!choice) return;

  const isDebug = choice === "ota" && el.debugModeCheckbox.checked;
  recordActionType(choice === "bds" ? "bds" : (isDebug ? "debug" : "ota"));
  setSubmenuOpen(false);

  if (!state.hasBridge) {
    runPreviewSimulation(choice);
    return;
  }

  openSheet(el.logSheet);
  el.logOutput.textContent = t().logStarting;
  showToast(t().toastTaskStarting, 0);
  renderStatus({
    ...state.status,
    RUNNING: "1",
    STATE: "running",
    MESSAGE: t().toastTaskStarting
  });
  setTimeout(() => {
    if (choice === "bds") startBdsTools();
    else startFlash();
  }, 50);
}

function startFlash() {
  const dict = t();
  const isDebug = el.debugModeCheckbox.checked;
  const withEfisp = el.updateEfispCheckbox.checked;
  const mode = isDebug ? "debug" : (withEfisp ? "update-efisp" : "skip-efisp");
  try {
    const out = parseKeyValue(runScript("start", mode));
    if (out.STARTED === "1" || out.ALREADY_RUNNING || out.FINISHED) {
      state.taskStartedInSession = true;
    }
    if (out.ALREADY_RUNNING || out.STARTED === "1") showToast(dict.toastTaskInProgress, 0);
    else if (out.FINISHED === "success") showToast(isDebug ? dict.toastDebugDone : dict.toastFlashDone);
    else if (out.FINISHED === "warning") showToast(dict.toastBlWarn);
    else if (out.FINISHED === "error") showToast(dict.toastFailed);
    else showToast(dict.toastStartError);
  } catch (err) {
    showToast(`${dict.toastStartError}: ${err.message}`);
  }
  manualRefresh(false);
}

function startBdsTools() {
  const dict = t();
  try {
    const out = parseKeyValue(runScript("start", "update-bds-tools"));
    if (out.STARTED === "1" || out.ALREADY_RUNNING || out.FINISHED) {
      state.taskStartedInSession = true;
    }
    if (out.ALREADY_RUNNING || out.STARTED === "1") showToast(dict.toastTaskInProgress, 0);
    else if (out.FINISHED === "success") showToast(dict.toastBdsDone);
    else if (out.FINISHED === "error") showToast(dict.toastFailed);
    else showToast(dict.toastStartError);
  } catch (err) {
    showToast(`${dict.toastStartError}: ${err.message}`);
  }
  manualRefresh(false);
}

function clearLog() {
  const dict = t();
  if (!state.hasBridge) {
    el.logOutput.textContent = dict.logEmpty;
    showToast(dict.toastLogCleared);
    return;
  }
  try {
    const out = parseKeyValue(runScript("clear-log"));
    if (out.BUSY === "1") { showToast(dict.toastLogBusy); return; }
    showToast(dict.toastLogCleared);
  } catch (err) {
    showToast(`${dict.toastStartError}: ${err.message}`);
  }
  manualRefresh(false);
}

async function copyLog() {
  const dict = t();
  const text = el.logOutput.textContent || "";
  try {
    if (navigator.clipboard?.writeText) {
      await navigator.clipboard.writeText(text);
      showToast(dict.toastCopied);
      return;
    }
    const ta = document.createElement("textarea");
    ta.value = text;
    ta.style.position = "fixed";
    ta.style.opacity = "0";
    document.body.appendChild(ta);
    ta.select();
    const ok = document.execCommand("copy");
    document.body.removeChild(ta);
    showToast(ok ? dict.toastCopied : dict.toastCopyFail);
  } catch {
    showToast(dict.toastCopyFail);
  }
}

function schedulePoll(ms) {
  clearTimeout(state.pollTimer);
  state.pollTimer = setTimeout(poll, ms);
}

function poll() {
  const prevRunning = state.status?.RUNNING === "1";
  const s = refreshStatus(false);
  const nowRunning = s?.RUNNING === "1";
  if (nowRunning || prevRunning) refreshLog();
  if (prevRunning && !nowRunning) {
    readSystemInfo();
    const finished = s || state.status || {};
    renderStatus(finished);
    if (finished.STATE === "success") {
      showToast(state.lastActionType === "bds"
        ? t().toastBdsDone
        : (state.lastActionType === "debug" ? t().toastDebugDone : t().toastFlashDone));
    } else if (finished.STATE === "warning") {
      showToast(t().toastBlWarn);
    } else if (finished.STATE === "error") {
      showToast(t().toastFailed);
    } else {
      hideToast();
    }
  }
  schedulePoll(nowRunning ? 1500 : 6000);
}

function manualRefresh(notify = false) {
  clearTimeout(state.pollTimer);
  el.refreshBtn.classList.add("spinning");
  setTimeout(() => el.refreshBtn.classList.remove("spinning"), 550);
  if (!state.hasBridge) {
    if (notify) showToast(t().toastRefreshed);
    return;
  }
  state.prevStatusRaw = "";
  const s = refreshStatus(true);
  refreshLog();
  if (s?.RUNNING === "1") {
    showToast(t().toastTaskInProgress, 0);
  } else {
    readSystemInfo();
    renderStatus(s || state.status || {});
    if (notify) showToast(t().toastRefreshed);
  }
  schedulePoll(s?.RUNNING === "1" ? 1500 : 6000);
}

function bindEvents() {
  el.refreshBtn.addEventListener("click", () => manualRefresh(true));
  el.heroCard.addEventListener("click", () => manualRefresh(true));
  el.openLogTopBtn.addEventListener("click", openLogSheet);
  el.openSettingsTopBtn.addEventListener("click", () => openSheet(el.settingsSheet));

  el.flashEntryBtn.addEventListener("click", () => setSubmenuOpen(!state.submenuOpen));
  el.optOtaBtn.addEventListener("click", () => selectSubOption("ota"));
  el.optBdsBtn.addEventListener("click", () => selectSubOption("bds"));
  el.submenuNextBtn.addEventListener("click", () => {
    if (state.selectedChoice) openConfirmModal(state.selectedChoice);
  });

  el.otaAckCheckbox.addEventListener("change", () => {
    el.startFlashBtn.disabled = !el.otaAckCheckbox.checked;
  });
  el.cancelFlashBtn.addEventListener("click", () => closeSheet(el.confirmModal));
  el.startFlashBtn.addEventListener("click", executeSelectedFlash);
  el.confirmModal.addEventListener("click", (e) => {
    if (e.target === el.confirmModal) closeSheet(el.confirmModal);
  });

  el.copyLogBtn.addEventListener("click", copyLog);
  el.clearLogBtn.addEventListener("click", clearLog);
  el.closeLogBtn.addEventListener("click", () => closeSheet(el.logSheet));
  el.logSheet.addEventListener("click", (e) => {
    if (e.target === el.logSheet) closeSheet(el.logSheet);
  });

  el.closeSettingsBtn.addEventListener("click", () => closeSheet(el.settingsSheet));
  el.settingsSheet.addEventListener("click", (e) => {
    if (e.target === el.settingsSheet) closeSheet(el.settingsSheet);
  });

  el.debugModeCheckbox.addEventListener("change", syncEntryAndOptions);
  el.updateEfispCheckbox.addEventListener("change", syncEntryAndOptions);

  document.querySelectorAll("[data-theme-val]").forEach((btn) => {
    btn.addEventListener("click", () => {
      const val = btn.dataset.themeVal;
      try { localStorage.setItem("bl_flasher_theme", val); } catch {}
      applyTheme(val);
    });
  });

  document.querySelectorAll("[data-lang-val]").forEach((btn) => {
    btn.addEventListener("click", () => {
      const val = btn.dataset.langVal;
      state.manualLang = true;
      try { localStorage.setItem("bl_flasher_lang", val); } catch {}
      applyLanguage(val);
    });
  });

  document.querySelectorAll("[data-sim-val]").forEach((btn) => {
    btn.addEventListener("click", () => {
      clearPreviewTimers();
      loadPreviewScene(btn.dataset.simVal);
      renderStatus(state.status);
    });
  });
}

function init() {
  try {
    const savedTheme = localStorage.getItem("bl_flasher_theme");
    if (savedTheme === "auto" || savedTheme === "light" || savedTheme === "dark") {
      state.theme = savedTheme;
    }
    const savedLang = localStorage.getItem("bl_flasher_lang");
    if (savedLang === "zh" || savedLang === "en") {
      state.lang = savedLang;
      state.manualLang = true;
    }
    const savedAction = localStorage.getItem("bl_flasher_last_action");
    if (savedAction === "ota" || savedAction === "bds" || savedAction === "debug") {
      state.lastActionType = savedAction;
    }
  } catch {}

  applyTheme(state.theme);
  bindEvents();

  const dir = detectModuleDir();
  if (dir) {
    state.hasBridge = true;
    state.moduleDir = dir;
    state.scriptPath = `${dir}/bin/bl_flasher.sh`;
    try {
      const session = parseKeyValue(runScript("begin-session"));
      if (session.READY !== "1") showToast(t().toastSessionInitFailed);
    } catch (err) {
      showToast(`${t().toastSessionInitFailed}: ${err.message}`);
    }
    el.previewSimSection.classList.add("hidden");
    readSystemInfo();
    applyLanguage(state.lang);
    manualRefresh(false);
  } else {
    state.hasBridge = false;
    el.previewSimSection.classList.remove("hidden");
    loadPreviewScene("normal");
    applyLanguage(state.lang);
  }
}

window.__BL_FLASHER_LOADED__ = true;
init();
