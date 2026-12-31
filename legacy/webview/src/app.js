const api = window.voxel

const PAGE_TITLES = {
  home: '首页',
  versions: '版本下载',
  mods: '内容下载',
  settings: '设置',
  logs: '运行日志'
}

const TYPE_META = {
  release: { label: '正式版', className: 'release' },
  snapshot: { label: '快照', className: 'snapshot' },
  old_beta: { label: '远古 Beta', className: 'old_beta' },
  old_alpha: { label: '远古 Alpha', className: 'old_alpha' }
}

const LOADER_ORDER = ['vanilla', 'fabric', 'quilt', 'forge', 'neoforge', 'liteloader']
const LOADER_NAMES = {
  vanilla: '原版',
  fabric: 'Fabric',
  quilt: 'Quilt',
  forge: 'Forge',
  neoforge: 'NeoForge',
  liteloader: 'LiteLoader'
}

/**
 * 各加载器的图形标识。
 * 用内联 SVG 而不是外链图片：单 exe 分发、离线可用，也不需要给 WebView 放行外部资源。
 */
const LOADER_LOGOS = {
  // 原版：草方块剖面（与启动器图标同源）
  vanilla: `<svg viewBox="0 0 24 24" fill="none"><path d="M12 3l8 4.5v9L12 21l-8-4.5v-9L12 3z" fill="currentColor" opacity=".9"/><path d="M4 7.5L12 12l8-4.5M12 12v9" stroke="var(--panel, #0a0a0a)" stroke-width="1.2"/></svg>`,
  // Fabric：梭形编织
  fabric: `<svg viewBox="0 0 24 24" fill="none"><path d="M4 12c2.5-4.5 5.5-6.5 8-6.5S17.5 7.5 20 12c-2.5 4.5-5.5 6.5-8 6.5S6.5 16.5 4 12z" fill="currentColor" opacity=".85"/><path d="M8 12h8" stroke="var(--panel, #0a0a0a)" stroke-width="1.4"/></svg>`,
  // Quilt：方格拼接
  quilt: `<svg viewBox="0 0 24 24" fill="none"><rect x="4" y="4" width="7" height="7" fill="currentColor" opacity=".9"/><rect x="13" y="4" width="7" height="7" fill="currentColor" opacity=".55"/><rect x="4" y="13" width="7" height="7" fill="currentColor" opacity=".55"/><rect x="13" y="13" width="7" height="7" fill="currentColor" opacity=".9"/></svg>`,
  // Forge：铁砧
  forge: `<svg viewBox="0 0 24 24" fill="none"><path d="M5 6h11l3 3-2 1H9v2h7l-1 3H9v3H6v-3H4v-2h3V9H5V6z" fill="currentColor" opacity=".9"/></svg>`,
  // NeoForge：铁砧 + 火焰
  neoforge: `<svg viewBox="0 0 24 24" fill="none"><path d="M12 3c2 3 1 4.5 1 6 0 1 .8 1.6 1.6 1.2.9-.4 1.2-1.4 1-2.3 2 2 3.4 4.2 3.4 6.6A6 6 0 0 1 6 14.5C6 11 8.6 7.4 12 3z" fill="currentColor" opacity=".9"/></svg>`,
  // LiteLoader：轻量积木
  liteloader: `<svg viewBox="0 0 24 24" fill="none"><rect x="5" y="5" width="6" height="6" fill="currentColor" opacity=".9"/><rect x="13" y="5" width="6" height="6" fill="currentColor" opacity=".55"/><rect x="9" y="13" width="6" height="6" fill="currentColor" opacity=".8"/></svg>`,
}
/**
 * 版本"真身"描述：无论实例被改成什么名字，都始终显示它实际是哪个游戏版本 + 哪个加载器。
 *
 * 形如 "1.21.1-fabric-0.20.1" 的实例 → "Minecraft 1.21.1 · Fabric 0.20.1"
 * 纯原版实例                       → "Minecraft 1.21.1"
 * 用户自定义名会遮掉这些信息，所以这个名字要一直挂在标题下面。
 */
function versionIdentity(version) {
  if (!version) return ''
  const id = version.id || ''

  // 先按 id 解析加载器派生实例
  const match = /^(.+?)-(fabric|forge|neoforge|quilt)-(.+)$/.exec(id)
  if (match) {
    return `Minecraft ${match[1]} · ${loaderDisplay(match[2])} ${match[3]}`
  }

  // 后端解析出的本地实例信息
  if (version.local) {
    const base = version.baseVersion || ''
    const loader = version.loader && version.loader !== 'vanilla' ? version.loader : ''
    if (base && loader) return `Minecraft ${base} · ${loaderDisplay(loader)}`
    if (base) return `Minecraft ${base}`
    return `本地实例 ${id}`
  }

  // 官方原版版本
  return `Minecraft ${id}`
}

/** 已安装列表里补一句这个版本的数据放哪儿（隔离 / 共用）。 */
function isolationSuffix(version) {
  if (!version || !version.installed) return ''
  if (version.isolated) {
    const mode = version.isolation === 'on' ? '单独指定' : '全局策略'
    return ` · 已隔离（${mode}）`
  }
  return ' · 共用 .minecraft'
}

/**
 * 版本图标。
 * MC 里的"方块"图标用统一的等距立方体绘制，按方块名取不同配色，
 * 省掉给每个方块存一张图片。custom 表示用户上传的 PNG。
 */
const BLOCK_ICONS = {
  'blocks/grass':    { top: '#9ed36a', left: '#7a5a3a', right: '#5f4527' },
  'blocks/stone':    { top: '#b8b8b8', left: '#8f8f8f', right: '#6e6e6e' },
  'blocks/dirt':     { top: '#9e7b52', left: '#7a5c3a', right: '#5d452a' },
  'blocks/oak':      { top: '#c8a06a', left: '#a37d4c', right: '#7d5f37' },
  'blocks/diamond':  { top: '#8fe3d8', left: '#57bfb4', right: '#3a9a90' },
  'blocks/gold':     { top: '#ffe27a', left: '#e0b83c', right: '#b8932a' },
  'blocks/redstone': { top: '#f06868', left: '#c73c3c', right: '#9a2a2a' },
  'blocks/emerald':  { top: '#8de08d', left: '#4fb94f', right: '#348a34' },
  'blocks/lapis':    { top: '#6f94e8', left: '#3f63c4', right: '#2c4899' },
  'blocks/obsidian': { top: '#3a2f52', left: '#2a2140', right: '#1b152c' },
}

/**
 * 图片图标：由 assets/ 下的 PNG 提供，dev 模式从磁盘读、发布版从内嵌资源读。
 * key 会存进版本 meta 的 icon 字段，文件名必须是平铺在 assets/ 下的唯一名字。
 */
const IMAGE_ICONS = {
  'images/grass':         { file: 'vi-grass.png',         label: '草方块' },
  'images/dirt':          { file: 'vi-dirt.png',          label: '泥土' },
  'images/cobblestone':   { file: 'vi-cobblestone.png',   label: '圆石' },
  'images/coal-ore':      { file: 'vi-coal-ore.png',      label: '煤矿石' },
  'images/iron-ore':      { file: 'vi-iron-ore.png',      label: '铁矿石' },
  'images/diamond-ore':   { file: 'vi-diamond-ore.png',   label: '钻石矿石' },
  'images/copper-ore':    { file: 'vi-copper-ore.png',    label: '铜矿石' },
  'images/iron-block':    { file: 'vi-iron-block.png',    label: '铁块' },
  'images/gold-block':    { file: 'vi-gold-block.png',    label: '金块' },
  'images/lapis-block':   { file: 'vi-lapis-block.png',   label: '青金石块' },
  'images/emerald-block': { file: 'vi-emerald-block.png', label: '绿宝石块' },
  'images/ice':           { file: 'vi-ice.png',           label: '冰' },
  'images/netherite-block': { file: 'vi-netherite-block.png', label: '下界合金块' },
  'images/forge':         { file: 'forge.png',            label: 'Forge' },
  'images/neoforge':      { file: 'neoforge.png',         label: 'NeoForge' },
  'images/fabric':        { file: 'fabric.png',           label: 'Fabric' },
  'images/quilt':         { file: 'quilt.png',            label: 'Quilt' },
  'images/liteloader':    { file: 'liteloader.png',       label: 'LiteLoader' },
}

const IMAGE_ICON_ORDER = Object.keys(IMAGE_ICONS)

// 没选图标时的默认值：草方块；模组加载器版本按加载器给对应图标
const DEFAULT_VERSION_ICON = 'images/grass'
function defaultVersionIcon(version) {
  const loader = String(version?.loader || '').toLowerCase()
  if (['fabric','forge','neoforge','quilt','liteloader'].includes(loader)) {
    if (IMAGE_ICONS['images/' + loader]) return 'images/' + loader
  }
  return DEFAULT_VERSION_ICON
}

/** 图片图标对应的 <img> 标记；key 不是图片图标时返回空串。 */
function imageIconTag(key) {
  const meta = IMAGE_ICONS[key]
  return meta ? `<img src="${meta.file}" alt="" />` : ''
}

/** 生成一个等距方块 SVG 字符串。 */
function blockIconSvg(key, size = 18) {
  const c = BLOCK_ICONS[key] || BLOCK_ICONS['blocks/stone']
  return `<svg viewBox="0 0 24 24" width="${size}" height="${size}" fill="none" aria-hidden="true">
    <path d="M12 2.5l9 5v9l-9 5-9-5v-9l9-5z" fill="${c.left}" opacity=".35"/>
    <path d="M12 2.5l9 5-9 5-9-5 9-5z" fill="${c.top}"/>
    <path d="M12 12.5l9-5v9l-9 5v-9z" fill="${c.right}"/>
    <path d="M12 12.5l-9-5v9l9 5v-9z" fill="${c.left}"/>
  </svg>`
}

/** 渲染详情面板里的图标选择器。 */
function renderIconPicker(currentKey) {
  const picker = dom.detailIconPicker
  if (!picker) return
  const fragment = document.createDocumentFragment()
  for (const key of IMAGE_ICON_ORDER) {
    const button = document.createElement('button')
    button.type = 'button'
    button.className = 'icon-choice'
    if (key === currentKey) button.classList.add('active')
    const image = IMAGE_ICONS[key]
    button.title = image.label
    button.dataset.iconKey = key
    button.innerHTML = imageIconTag(key)
    button.addEventListener('click', () => setVersionIconKey(key))
    fragment.append(button)
  }
  picker.replaceChildren(fragment)
}

/** 把版本图标填进任意容器（详情头部、已安装列表通用）。 */
function fillVersionIcon(holder, version, size = 24) {
  if (!holder || !version) return
  if (version.icon === 'custom') {
    const img = document.createElement('img')
    img.alt = ''
    holder.replaceChildren(img)
    applyCustomVersionIcon(img, version.id)
    return
  }
  const iconKey = version.icon || defaultVersionIcon(version)
  holder.innerHTML = IMAGE_ICONS[iconKey] ? imageIconTag(iconKey) : blockIconSvg(iconKey, size)
}

/** 详情标题旁的大图标。 */
function renderDetailIcon(version) {
  const holder = dom.detailIcon
  if (!holder) return
  if (!version) {
    holder.innerHTML = ''
    return
  }
  if (version.icon === 'custom') {
    holder.innerHTML = `<img alt="" src="" />`
    applyCustomVersionIcon(holder.querySelector('img'), version.id)
    return
  }
  const iconKey = version.icon || defaultVersionIcon(version)
  holder.innerHTML = IMAGE_ICONS[iconKey]
    ? imageIconTag(iconKey)
    : blockIconSvg(iconKey, 24)
}

async function applyCustomVersionIcon(img, versionId) {
  try {
    const data = await invoke(api.getVersionIcon(versionId))
    if (data && img.isConnected) img.src = data
  } catch {
    /* 取不到就留空，不阻塞界面 */
  }
}

/** 选择内置方块图标。 */
async function setVersionIconKey(key) {
  const id = state.pendingVersion
  if (!id) return
  try {
    await invoke(api.renameVersion(id, undefined, key))
    const item = state.versions.find((v) => v.id === id)
    if (item) item.icon = key
    renderIconPicker(key)
    renderDetailIcon(item)
    renderVersionList()
  } catch (error) {
    toast(error.message, 'error')
  }
}

/** 上传自定义 PNG 作为版本图标。 */
async function uploadVersionIcon() {
  const id = state.pendingVersion
  if (!id) return
  try {
    const result = await invoke(api.setVersionIcon(id))
    if (result?.cancelled) return
    const item = state.versions.find((v) => v.id === id)
    if (item) item.icon = 'custom'
    renderDetailIcon(item)
    renderVersionList()
    toast('图标已更新', 'success')
  } catch (error) {
    toast(error.message, 'error')
  }
}

/** 单版本隔离覆盖：default 跟随全局，on / off 单独指定。 */
async function setVersionIsolation(mode) {
  const id = state.pendingVersion
  if (!id) return
  try {
    const result = await invoke(api.setVersionIsolation(id, mode))
    const item = state.versions.find((v) => v.id === id)
    if (item) {
      item.isolation = result?.isolation || ''
      item.isolated = Boolean(result?.isolated)
    }
    updateVersionDetail()
    renderInstalledVersions().catch(() => {})
    toast(
      result?.isolated
        ? `${id} 改为隔离：mods 与存档在 versions\\${id}\\`
        : `${id} 改为共用：mods 与存档在 .minecraft 根目录`,
      'success'
    )
    // 目录换了，内容页的"已安装"列表要重新扫
    state.mods.loadedKey = ''
    loadModsPage().catch(() => {})
  } catch (error) {
    toast(error.message, 'error')
    updateVersionDetail()
  }
}

/** 保存显示名称（失焦或回车时触发）。 */
async function commitDisplayName() {
  const id = state.pendingVersion
  if (!id || !dom.detailDisplayName) return
  const name = dom.detailDisplayName.value.trim()
  try {
    await invoke(api.renameVersion(id, name))
    const item = state.versions.find((v) => v.id === id)
    if (item) item.displayName = name
    renderVersionList()
    updateVersionDetail()
  } catch (error) {
    toast(error.message, 'error')
  }
}


const state = {
  settings: null,
  account: null,
  appInfo: null,
  gameDirDirty: false,
  versions: [],
  latest: { release: '', snapshot: '' },
  versionsSource: '',
  versionsError: '',
  versionsLoading: false,
  syncText: '',
  page: 'home',
  filter: 'release',
  search: '',
  visibleLimit: 120,
  pendingVersion: '',
  pendingLoader: 'vanilla',
  // Explicitly chosen loader build per loader type ('' / missing means newest stable).
  pendingLoaderVersion: {},
  loaderHistoryOpen: new Set(),
  loaderCache: new Map(),
  loaderRequests: new Map(),
  loaderRequestSeq: 0,
  // True while a loader is being installed into an independent version instance.
  installingLoader: false,
  // 正在安装的加载器类型（fabric/forge/...），用于在卡片上显示「安装中…」。
  installingLoaderType: '',
  saveTimer: null,
  saving: false,
  verifying: false,
  // Id of the version whose files are being verified, or '' when nothing is running. Bind the UI
  // state to the version so switching the selection never shows a stale "校验中".
  verifyingVersionId: '',
  pendingVerify: null,
  fullScreen: false,
  saveWaiters: [],
  pendingSave: {},
  saveError: '',
  launch: {
    status: 'idle',
    step: 0,
    percent: 0,
    indeterminate: false,
    title: '',
    detail: '',
    speed: '',
    crashed: false,
    error: '',
    hudCollapsed: false,
    cancelReady: false,
    // 当前界面在跟踪哪个会话（后端起多个游戏时，HUD 只显示自己发起的那个）
    sessionId: null
  },
  // 正在运行的游戏会话列表，来自后端 state 事件的 sessions
  runningGames: [],
  logs: [],
  hudTimer: null,
  // 下载任务清单：key = taskId（verify:<版本> / mod:<项目> / launch）
  // 每个任务 { id, kind, name, detail, percent, speed, status }
  // status: downloading | extracting | done | cancelled | error
  downloads: new Map(),
  loginBusy: false,
  authTab: 'offline',
  mods: {
    loading: false,
    installing: new Set(),
    results: [],
    total: 0,
    query: '',
    targetKey: '',
    loadedKey: '',
    error: '',
    requestSeq: 0,
    page: 1,
    installed: [],
    // 本地内容列表（带启用态、加载器、大小），与上面的文件名数组并存
    local: [],
    installedLoading: false,
    // mod | resourcepack | shader
    projectType: 'mod',
    // 搜索来源：modrinth / curseforge
    source: 'modrinth',
    // 用户自选的筛选版本与加载器；空表示跟随当前使用版本
    gameVersion: '',
    loader: '',
    // 目标实例 id；空 = 当前使用版本
    installTarget: '',
    // projectId -> data URL ('' when the project has no icon)
    icons: new Map()
  }
}

// Folder chosen for the next mod download ('' = ask the user, starting at the game directory).

const dom = {}
const avatarCache = new Map()
// Uploaded skin (data URL) shared by every avatar; empty when the account uses the pixel avatar.
state.skinDataUrl = state.skinDataUrl || ''
// Face of the online player (Microsoft / Yggdrasil) fetched by the main process; empty when the
// account has no accessible skin or the player is offline.
state.onlineFace = ''
// 皮肤模型：steve（经典）/ alex（纤细）。没自定义皮肤时决定用哪张默认皮肤。
state.skinModel = 'steve'
const dateFormatter = new Intl.DateTimeFormat('zh-CN', {
  year: 'numeric',
  month: '2-digit',
  day: '2-digit'
})

function setupAgreement() {
  const modal = dom.agreementModal
  if (!modal) return
  if (state.settings && state.settings.agreementAccepted) {
    modal.hidden = true
    return
  }
  modal.hidden = false
  const agree = dom.agreeAgreement
  const decline = dom.declineAgreement
  if (decline) {
    decline.addEventListener('click', () => {
      try { api.closeWindow() } catch (_) { window.close() }
    })
  }
  if (agree) {
    agree.addEventListener('click', async () => {
      agree.disabled = true
      try {
        const data = await invoke(api.saveSettings({ agreementAccepted: true }))
        state.settings = { ...state.settings, ...(data || {}) }
        modal.hidden = true
        toast('已同意用户协议', 'success')
      } catch (error) {
        toast('协议确认保存失败：' + error.message, 'error')
      } finally {
        agree.disabled = false
      }
    })
  }
}

init().catch(function (e) {
  console.error('[Voxel] init 失败：', e)
  showBootError(e)
})

async function init() {
  cacheDom()
  if (!api) {
    showBootError(new Error('启动器桥接模块未能加载，请重新启动启动器。'))
    return
  }
  if (api.platform === 'darwin') document.body.classList.add('platform-darwin')

  // 绑定事件：单个模块出错不能让整个启动流程卡死。
  // 即使某个 bind 抛错，也要继续走到 setBoot，让用户看到进度而非永远停在默认文案。
  try {
    bindWindowControls()
    bindNavigation()
    bindHome()
    bindVersions()
    bindMods()
    bindSettings()
    bindDirectorySettings()
    bindAppearance()
    bindAccount()
    bindLogs()
    bindHud()
    bindKeyboard()
    subscribeGameEvents()
  } catch (bindError) {
    console.error('[Voxel] 事件绑定阶段出错：', bindError)
  }

  setBoot(8, '正在读取本地配置…')
  renderLogEmpty()

  try {
    const bootstrap = await invoke(api.bootstrap())
    state.settings = bootstrap.settings
    state.account = bootstrap.account
    state.appInfo = bootstrap.appInfo
    setupAgreement()
    if (bootstrap.gameState?.status) {
      state.launch.status = bootstrap.gameState.status
      state.launch.cancelReady = bootstrap.gameState.status === 'launching'
    }

    applySettingsToUI()
    renderAccount()
    // Fetch the uploaded skin before the first paint of the avatars so the lobby shows the real head.
    preloadSkinImages()
    await loadSkin().catch(() => {})
    updateSettingsMeta()
    updateStaticInfo()
    appendLog('INFO', 'Voxel Launcher 已就绪，正在同步 Minecraft 版本清单。')

    setBoot(38, '正在同步版本清单…')
    await loadVersions(false)

    // 老实例可能还是 inheritsFrom 挂父版本：后台独立化一次，之后父版本可单独删
    makeInstancesIndependent().catch(() => {})

    setBoot(100, '准备就绪')
    setTimeout(hideBoot, 300)
    refreshHomeLoader()
  } catch (error) {
    console.error('Launcher initialization failed:', error)
    showBootError(error)
  }
}

// 把还挂在父版本上的实例改成自包含，启动时静默跑一次
async function makeInstancesIndependent() {
  const result = await invoke(api.makeVersionsIndependent())
  const changed = result?.changed || []
  if (!changed.length) return
  await loadVersions(true).catch(() => {})
  renderInstalledVersions()
  toast(`已把 ${changed.length} 个实例改为独立（${changed.join('、')}）`, 'success')
}

function cacheDom() {
  const ids = [
    'bootScreen', 'bootBar', 'bootText', 'bootRetry',
    'pageTitle', 'tbStatusDot', 'tbStatusText',
    'windowMinimize', 'windowMaximize', 'maximizeIcon', 'windowFullScreen', 'windowClose',
    'sideStatusLabel', 'sideStatusText', 'sideProgress', 'sideAccount', 'sideAvatar',
    'downloadsList',
    'sideAccountName', 'sideAccountType', 'sideEmelVersion',
    'syncChip', 'syncText', 'homeRefresh',
    'heroInstanceChip', 'heroVersion', 'heroLoader', 'changeVersion', 'launchStateLabel',
    'accountCard', 'homeAvatar', 'homeAccountName', 'homeAccountType',
    'homeJavaMode', 'homeMemory', 'openGameFolder',
    'launchButton', 'launchButtonLabel', 'launchButtonSub', 'launchHint', 'cancelLaunch', 'runningGames',
    'runtimeMemoryValue', 'runtimeMemoryText', 'runtimeJava', 'runtimeInstalled',
    'quickVersions', 'versionsRefresh', 'versionSearch', 'versionCount', 'versionList',
    'loadMoreVersions', 'detailType', 'detailVersion', 'detailInstalled', 'detailDate',
    'loaderOptions', 'loaderHint', 'downloadVersion',
    'openVersionsFolder',
    'modsRefresh', 'modSourceToggle', 'modSearchInput', 'modSearchBtn', 'modsTarget', 'modsTargetLabel',
    'modsCompat', 'modsCompatTitle', 'modsCompatText', 'modsResultMeta', 'modResults', 'modPagination',
    'modsGameVersion', 'modsLoaderName', 'modsFolderPath', 'modsDirHint', 'chooseModDir',
    'installedModsCount', 'installedModsTitle', 'installedModsList',
    'importModpack', 'modpackHint',
    'saveState', 'settingsAvatar', 'settingsAccountName', 'settingsAccountType',
    'settingsLogin', 'settingsLogout',
    'maxMemory', 'maxMemoryValue', 'maxMemoryLimit', 'minMemory', 'minMemoryValue',
    'minMemoryLimit', 'systemMemory', 'windowWidth', 'windowHeight', 'fullscreen', 'collapseDelay',
    'gameChinese',
    'javaModeControl', 'javaManualField', 'javaPath', 'browseJava', 'jvmArgs',
    'isolationMode',
    'downloadSource', 'curseForgeApiKey',
    'uiScale', 'uiScaleValue', 'fontScale', 'fontScaleValue', 'accentColor',
    'accentColorValue', 'themeSwatches',
    'gameDirPath', 'gameDirInput', 'browseGameDir', 'applyGameDir', 'resetGameDir',
    'gameDirFeedback', 'gameDirMode', 'versionsDirPath', 'modsDirPath', 'savesDirPath',
    'resourcepacksDirPath', 'shaderpacksDirPath', 'logsDirPath', 'crashReportsDirPath', 'userDataPath',
    'aboutLauncher', 'aboutPlatform',
    'copyLogs', 'clearLogs', 'openLatestLog', 'logConsole', 'logCount', 'logLiveDot',
    'agreementModal', 'agreeAgreement', 'declineAgreement',
    'accountModal', 'closeAccountModal', 'modalAvatar', 'modalAccountName',
    'microsoftEmail',
    'uploadSkin', 'clearSkin', 'skinFeedback',
    'modalAccountType', 'modalAuthBadge', 'usernameInput', 'offlineLoginButton',
    'microsoftLoginButton', 'yggdrasilServer', 'yggdrasilUsername', 'yggdrasilPassword',
    'yggdrasilLoginButton', 'loginError',
    'launchHud', 'hudKicker', 'hudTitle', 'hudPhases', 'hudBar', 'hudPercent',
    'hudDetail', 'hudSpeed', 'hudCollapse', 'hudRetry', 'hudLogs', 'hudHide', 'hudCancel',
    'hudPill', 'hudPillText', 'hudPillPercent', 'toastStack',
    'installedList', 'installedSummary', 'installedRefresh',
    'contentGameVersion', 'contentLoader', 'contentInstallTarget',
    'detailIcon', 'detailDisplayName', 'detailIconPicker', 'detailUploadIcon', 'detailIsolation',
    'downloadProgress', 'downloadProgressText', 'downloadBarFill'
  ]

  for (const id of ids) dom[id] = document.getElementById(id)
  dom.navItems = Array.from(document.querySelectorAll('.nav-item'))
  dom.pages = Array.from(document.querySelectorAll('[data-page-panel]'))
  dom.filterTabs = Array.from(document.querySelectorAll('.filter-tab'))
  dom.javaSegments = Array.from(document.querySelectorAll('[data-java-mode]'))
  dom.authTabs = Array.from(document.querySelectorAll('[data-auth-tab]'))
  dom.authPanes = Array.from(document.querySelectorAll('[data-auth-pane]'))
  dom.themeSwatches = Array.from(document.querySelectorAll('.theme-swatch'))
  dom.themeModeButtons = Array.from(document.querySelectorAll('[data-theme-mode]'))
}

function bindWindowControls() {
  dom.windowMinimize.addEventListener('click', () => api.minimizeWindow())
  dom.windowMaximize.addEventListener('click', () => api.toggleMaximizeWindow())
  dom.windowFullScreen.addEventListener('click', () => toggleFullScreen().catch(() => {}))
  dom.windowClose.addEventListener('click', () => api.closeWindow())

  api.onWindowState(({ maximized, fullScreen }) => {
    if (typeof fullScreen === 'boolean') applyFullScreenState(fullScreen)
    if (typeof maximized !== 'boolean') return
    const use = dom.maximizeIcon.querySelector('use')
    use.setAttribute('href', maximized ? '#i-restore' : '#i-maximize')
    dom.windowMaximize.setAttribute('aria-label', maximized ? '还原窗口' : '最大化窗口')
  })
}

/** Track the window fullscreen state so Escape/F11 behave like the native shortcut. */
function applyFullScreenState(fullScreen) {
  state.fullScreen = Boolean(fullScreen)
  document.body.classList.toggle('is-fullscreen', state.fullScreen)
  dom.windowFullScreen.setAttribute('aria-label', state.fullScreen ? '退出全屏（F11）' : '全屏（F11）')
  dom.windowFullScreen.setAttribute('title', state.fullScreen ? '退出全屏（F11）' : '全屏（F11）')
  const use = dom.windowFullScreen.querySelector('use')
  if (use) use.setAttribute('href', state.fullScreen ? '#i-collapse' : '#i-expand')
}

async function toggleFullScreen() {
  const next = await invoke(api.toggleFullScreen())
  if (typeof next === 'boolean') applyFullScreenState(next)
}

function bindNavigation() {
  document.addEventListener('click', (event) => {
    const target = event.target instanceof Element ? event.target.closest('[data-page]') : null
    if (!target) return
    const page = target.dataset.page
    if (page && PAGE_TITLES[page]) navigate(page)
  })

  document.addEventListener('click', async (event) => {
    if (!(event.target instanceof Element)) return
    // 内容页的两个「打开文件夹」：开当前目标真正落盘的那个目录（实例或共用）
    const modsButton = event.target.closest('[data-open-mods]')
    if (modsButton) {
      try {
        await invoke(api.openPath(resolveContentFolder()))
      } catch (error) {
        toast(error.message, 'error')
      }
      return
    }
    const target = event.target.closest('[data-open-path]')
    if (!target) return
    try {
      await invoke(api.openPath(target.dataset.openPath))
    } catch (error) {
      toast(error.message, 'error')
    }
  })
}

function bindHome() {
  dom.accountCard.addEventListener('click', openAccountModal)
  dom.sideAccount.addEventListener('click', openAccountModal)
  dom.changeVersion.addEventListener('click', () => navigate('versions'))
  dom.launchButton.addEventListener('click', handleLaunch)
  dom.cancelLaunch.addEventListener('click', handleCancelLaunch)
  dom.hudCancel.addEventListener('click', handleCancelLaunch)
  // 首页顶部的同步条已移除，这里保持可选，避免元素不存在时抛错
  if (dom.homeRefresh) dom.homeRefresh.addEventListener('click', () => loadVersions(true))

  // 下载页三视图
  document.querySelectorAll('[data-download-tab]').forEach((button) => {
    button.addEventListener('click', () => switchDownloadTab(button.dataset.downloadTab))
  })
  if (dom.installedRefresh) dom.installedRefresh.addEventListener('click', () => renderInstalledVersions())

  // 版本下载页只保留"使用"语义；文件补齐由启动流程负责，这里不再挂下载/校验按钮
  // 自定义版本名与图标
  if (dom.detailDisplayName) {
    dom.detailDisplayName.addEventListener('blur', () => commitDisplayName())
    // 记住用户是否真的改过名字：新建实例/装加载器时只有这里被编辑过才拿它当实例名，
    // 否则沿用后端自动编号，避免把版本的显示名（比如「我的 1.21」）误当成目录名。
    dom.detailDisplayName.addEventListener('input', () => {
      dom.detailDisplayName.dataset.dirty = '1'
    })
    dom.detailDisplayName.addEventListener('keydown', (event) => {
      if (event.key === 'Enter') {
        event.preventDefault()
        dom.detailDisplayName.blur()
      }
    })
  }
  if (dom.detailUploadIcon) {
    dom.detailUploadIcon.addEventListener('click', () => uploadVersionIcon())
  }

  if (dom.detailIsolation) {
    dom.detailIsolation.addEventListener('change', () => setVersionIsolation(dom.detailIsolation.value))
  }

  // 内容类型（模组 / 资源包 / 光影包）
  document.querySelectorAll('[data-content-type]').forEach((button) => {
    button.addEventListener('click', () => setContentType(button.dataset.contentType))
  })
  if (dom.contentGameVersion) {
    dom.contentGameVersion.addEventListener('change', () => {
      state.mods.gameVersion = dom.contentGameVersion.value
      state.mods.loadedKey = ''
      if (typeof loadModsPage === 'function') loadModsPage()
    })
  }
  if (dom.contentLoader) {
    dom.contentLoader.addEventListener('change', () => {
      state.mods.loader = dom.contentLoader.value
      state.mods.loadedKey = ''
      if (typeof loadModsPage === 'function') loadModsPage()
    })
  }
  if (dom.contentInstallTarget) {
    dom.contentInstallTarget.addEventListener('change', () => {
      state.mods.installTarget = dom.contentInstallTarget.value
      // 换了目标目录，「已安装」列表要跟着换，否则会列出另一个目录里的文件
      state.mods.installed = []
      loadInstalledMods(true)
      if (typeof updateModsTargetUI === 'function') updateModsTargetUI(getModTarget())
    })
  }
  dom.versionsRefresh.addEventListener('click', () => loadVersions(true))
  dom.openGameFolder.addEventListener('click', () => openPath('game'))
  dom.openVersionsFolder.addEventListener('click', () => openPath('versions'))
}

async function handleVerifyVersion() {
  const versionId = state.pendingVersion || state.settings.version
  if (!versionId) {
    toast('请先在版本下载页选择一个版本', 'error')
    return
  }
  if (state.verifyingVersionId) {
    toast(
      state.verifyingVersionId === versionId ? '该版本正在校验中' : '请等待当前校验完成',
      'error'
    )
    return
  }
  state.verifyingVersionId = versionId
  renderVerifyButton()
  appendLog('INFO', `开始校验 ${versionId} 的游戏文件…`)
  try {
    const result = await invoke(api.verifyFiles(versionId))
    const summary = result?.summary || {}
    appendLog(
      'INFO',
      `校验完成：缺失 ${summary.missing ?? 0} 个，修补 ${result?.repaired ?? 0} 个，损坏 ${summary.corrupt ?? 0} 个`
    )
    if (result?.ok) toast('游戏文件完整，无需修补')
    else if ((result?.remaining ?? 0) > 0) toast(`仍有 ${result.remaining} 个文件缺失，请检查网络后重试`, 'error')
    else toast('修补完成')
  } catch (error) {
    appendLog('ERROR', `校验失败：${error.message}`)
    toast(error.message, 'error')
  } finally {
    // Always release: the button state is derived from `verifyingVersionId` on the next render.
    state.verifyingVersionId = ''
    renderVerifyButton()
  }
}

/**
 * The verify button belongs to the selected version. While another version is being verified the
 * button must look normal (and explain why it is unavailable) instead of showing a stale spinner.
 */
function renderVerifyButton() {
  // 版本下载页已不再提供下载/校验按钮（文件由启动流程自动补齐），
  // 这里保留空实现，避免其它调用点报错。
}

/**
 * 下载选中版本；已安装的版本则新建一个同配置实例。
 * game_verify 会把缺失的 client jar、libraries、assets 补齐，所以两条路径共用同一条链路：
 * 首次下载 = 装源版本；已安装再点 = 复制成新实例（文件共享，校验很快）。
 */
async function handleDownloadVersion() {
  let id = state.pendingVersion || state.settings.version
  if (!id) {
    toast('请先选择一个版本', 'error')
    return
  }
  // 加载器卡片只是"选择"：真正开始安装要按下面的下载按钮。
  // 和原版下载共用一个按钮，少一个入口，也避免误触。
  const activeLoader = state.pendingLoader || 'vanilla'
  if (activeLoader !== 'vanilla') {
    const option = (state.loaderCache.get(id) || {})[activeLoader] || {}
    const chosen = state.pendingLoaderVersion[activeLoader] || option.version || ''
    await installLoaderInstance(id, activeLoader, chosen)
    return
  }
  if (state.verifyingVersionId) {
    toast(
      state.verifyingVersionId === id ? '该版本正在下载/校验中' : '请等待当前任务完成',
      'error'
    )
    return
  }

  const button = dom.downloadVersion
  const sourceVersion = state.versions.find((v) => v.id === id)
  const wasInstalled = Boolean(sourceVersion?.installed || sourceVersion?.local)

  if (wasInstalled) {
    // 已安装：新建一个继承自它的实例，而不是原地修补。
    // 实例名直接取右侧详情里的「显示名称」输入框，不再弹原生 prompt：
    // 只有用户真的改过这里才用它，留空则由后端按 <版本>-2、-3 自动编号。
    const edited = dom.detailDisplayName && dom.detailDisplayName.dataset.dirty === '1'
    const nameInput = edited ? dom.detailDisplayName.value.trim() : ''
    try {
      const created = await invoke(api.createInstance({ source: id, name: nameInput }))
      appendLog('INFO', `已创建实例 ${created.id}（基于 ${id}）`)
      id = created.id
    } catch (error) {
      appendLog('ERROR', `创建实例失败：${error.message}`)
      toast(error.message, 'error')
      return
    }
    state.pendingVersion = id
    // 只刷新本地版本列表，不必强制重拉官方清单（下载占满带宽时那个请求容易超时）
    await loadVersions().catch(() => {})
  }

  state.verifyingVersionId = id
  // 在左侧多任务列表登记：taskId 与后端 progress 事件里的 taskId 一致
  const verifyTaskId = `install:${id}`
  setDownloadTask(verifyTaskId, {
    kind: 'version',
    name: id,
    detail: '准备下载…',
    percent: 0,
    status: 'downloading'
  })
  if (button) {
    button.disabled = true
    button.textContent = '正在下载…'
  }
  if (dom.downloadProgress) dom.downloadProgress.hidden = false
  if (dom.downloadProgressText) dom.downloadProgressText.textContent = '准备下载…'
  if (dom.downloadBarFill) dom.downloadBarFill.style.width = '0%'

  appendLog('INFO', `开始下载 / 校验 ${id} …`)

  // 后端通过 game:event 的 progress 推百分比、已下载字节和瞬时速度
  let shownPercent = 0
  const stopProgress = api.onGameEvent((event) => {
    if (event.type !== 'progress') return
    const data = event.data || {}

    if (data.stage === 'extract') {
      // 用后端给的百分比（解压发生在哪一段就停在哪一段），不要硬写成 99%，
      // 否则「先解压 nativs 再下资源」的流程会让进度条先跳满再退回 60%。
      const percent = Math.max(shownPercent, Number(data.percent) || 0)
      shownPercent = percent
      if (dom.downloadBarFill) dom.downloadBarFill.style.width = `${Math.min(100, percent)}%`
      if (dom.downloadProgressText) dom.downloadProgressText.textContent = '正在解压运行库…'
      return
    }

    // 安装分几轮下载，后端已按阶段分配百分比；这里再兜一次单调递增，
    // 避免任何情况下进度条往回退，看起来像卡住。
    const percent = Math.max(shownPercent, Number(data.percent) || 0)
    shownPercent = percent
    if (dom.downloadBarFill) dom.downloadBarFill.style.width = `${Math.min(100, percent)}%`
    if (dom.downloadProgressText) {
      const parts = [`正在下载 ${data.typeLabel || '游戏文件'} ${Math.round(percent)}%`]
      const speed = Number(data.speed) || 0
      if (speed > 0) parts.push(`${formatSpeed(speed)}/s`)
      // 本轮下载收尾时后端会补一条 speed=0 的事件，别让它闪成"等待响应"
      else if (!data.finished) parts.push('等待响应…')
      dom.downloadProgressText.textContent = parts.join(' · ')
    }
  })

  try {
    const result = await invoke(api.installVersion(id))
    appendLog('INFO', `完成：${id} 已安装（jar / 库 / 资源 / natives 全部就位）`)
    if (result?.ok) {
      // 收尾：把进度条补满并换掉"正在下载"文案，避免完成后界面还停在 99% 让人以为没结束
      if (dom.downloadBarFill) dom.downloadBarFill.style.width = '100%'
      if (dom.downloadProgressText) dom.downloadProgressText.textContent = '安装完成'
      toast(wasInstalled ? `实例 ${id} 已创建` : `版本 ${id} 安装完成`, 'success')
    } else {
      toast('安装完成', 'success')
    }
    // 重新扫本地清单，"已安装"角标才会更新；不强制重拉官方 manifest
    await loadVersions().catch(() => {})
    // 新建的实例只在「已安装」视图里出现，装完直接切过去，省得用户找不到
    if (wasInstalled && result?.ok) switchDownloadTab('installed')
    else updateVersionDetail()
  } catch (error) {
    appendLog('ERROR', `下载失败：${error.message}`)
    toast(error.message, 'error')
    finishDownloadTask(verifyTaskId, error.message === '下载已取消' ? 'cancelled' : 'error')
  } finally {
    stopProgress()
    state.verifyingVersionId = ''
    if (dom.downloadProgress) dom.downloadProgress.hidden = true
    if (button) button.disabled = false
    if (state.downloads.has(verifyTaskId) && state.downloads.get(verifyTaskId).status !== 'cancelled' && state.downloads.get(verifyTaskId).status !== 'error') {
      finishDownloadTask(verifyTaskId, 'done')
    }
    updateVersionDetail()
  }
}

function bindVersions() {
  dom.filterTabs.forEach((tab) => {
    tab.addEventListener('click', () => {
      state.filter = tab.dataset.filter
      state.visibleLimit = 120
      dom.filterTabs.forEach((item) => item.classList.toggle('active', item === tab))
      renderVersionList()
    })
  })

  dom.versionSearch.addEventListener('input', () => {
    state.search = dom.versionSearch.value.trim().toLowerCase()
    state.visibleLimit = 120
    renderVersionList()
  })

  dom.versionList.addEventListener('click', (event) => {
    const item = event.target instanceof Element ? event.target.closest('[data-version]') : null
    if (!item) return
    // 任何版本都可以点开查看详情并下载——"选中"只是把详情面板指向它。
    // 真正的限制在"设为当前使用版本"那一步：只有已安装的版本才能被使用。
    selectVersion(item.dataset.version, { scroll: false })
  })

  dom.loadMoreVersions.addEventListener('click', () => {
    state.visibleLimit += 120
    renderVersionList()
  })

  dom.downloadVersion.addEventListener('click', handleDownloadVersion)
}

function bindMods() {
  dom.modsRefresh.addEventListener('click', () => {
    loadInstalledMods(true)
    toast('已刷新 mods 文件夹。', 'success')
  })

  if (dom.modSourceToggle) {
    dom.modSourceToggle.addEventListener('click', () => {
      if ((state.mods.projectType || 'mod') === 'modpack') {
        toast('CurseForge 整合包在线安装暂未接入，当前仅支持 Modrinth 整合包', 'info')
        return
      }
      state.mods.source = state.mods.source === 'curseforge' ? 'modrinth' : 'curseforge'
      state.mods.loadedKey = ''
      state.mods.results = []
      state.mods.query = ''
      searchMods('').catch(() => {})
    })
  }

  dom.modSearchBtn.addEventListener('click', () => {
    searchMods(dom.modSearchInput.value)
  })

  dom.modSearchInput.addEventListener('keydown', (event) => {
    if (event.key === 'Enter') {
      event.preventDefault()
      searchMods(dom.modSearchInput.value)
    }
  })

  dom.chooseModDir.addEventListener('click', () => chooseModDir(state.modSaveDir || state.appInfo?.modsDir || ''))

  if (dom.importModpack) {
    dom.importModpack.addEventListener('click', () => importLocalModpack())
  }
}

/** 选一个本地 zip / mrpack，解成一个独立实例。 */
async function importLocalModpack() {
  if (!dom.importModpack) return
  dom.importModpack.disabled = true
  let taskId = ''
  try {
    const path = await invoke(api.pickModpack())
    if (!path) return
    // 后端用的是 "modpack:<zip 路径>" 作为任务 id，这里必须一致，进度才会进左侧任务行
    taskId = `modpack:${path}`
    setDownloadTask(taskId, {
      kind: 'modpack',
      name: `整合包 ${path.split(/[\\/]/).pop()}`,
      detail: '准备安装…',
      percent: 0,
      status: 'downloading'
    })
    toast('正在导入整合包，游戏文件会一起装好，文件多的话要等一会儿…', 'info')
    const result = await invoke(api.importModpack({ path }))
    toast(`整合包已导入：实例 ${result.id}，${result.files} 个文件`, 'success')
    appendLog('INFO', `导入整合包 ${result.id}（${result.files} 个文件）`)
    finishDownloadTask(taskId, 'done')
    await loadVersions(true).catch(() => {})
    await loadInstalledMods(true)
  } catch (error) {
    toast(`导入失败：${error.message}`, 'error')
    if (taskId) finishDownloadTask(taskId, 'error')
  } finally {
    dom.importModpack.disabled = false
    resetSideStateIfIdle()
  }
}

// 后台任务（整合包 / 版本安装）结束后，把左侧状态栏从"正在下载…"恢复成待机，
// 否则会一直停在最后一条进度文案上。
function resetSideStateIfIdle() {
  if (state.launch.status === 'launching') return
  if (state.downloads.size > 0) return
  setSideState('idle', '准备就绪', '等待开始新的冒险', 0)
}

/**
 * Let the user pick where downloaded mods are written. The dialog starts at the game directory root
 * the first time; the picked folder is remembered for subsequent downloads in this session.
 */
async function chooseModDir(startDir) {
  try {
    const chosen = await invoke(api.chooseModDir(startDir || ''))
    if (!chosen) return ''
    state.modSaveDir = chosen
    updateModsTargetUI(getModTarget())
    toast(`模组将保存到 ${chosen}`, 'success')
    return chosen
  } catch (error) {
    toast(error.message, 'error')
    return ''
  }
}

function bindSettings() {
  dom.settingsLogin.addEventListener('click', openAccountModal)
  dom.settingsLogout.addEventListener('click', handleLogout)

  dom.maxMemory.addEventListener('input', () => {
    const max = Number(dom.maxMemory.value)
    if (state.settings.minMemory >= max) {
      state.settings.minMemory = Math.max(512, max - 512)
      dom.minMemory.value = String(state.settings.minMemory)
    }
    dom.minMemory.max = String(Math.max(1024, max - 512))
    state.settings.maxMemory = max
    updateMemoryFields()
    queueSave({ maxMemory: state.settings.maxMemory, minMemory: state.settings.minMemory })
  })

  dom.minMemory.addEventListener('input', () => {
    const max = Number(dom.minMemory.value)
    const maxAllowed = Number(dom.maxMemory.value) - 512
    state.settings.minMemory = Math.min(max, maxAllowed)
    if (max > maxAllowed) dom.minMemory.value = String(maxAllowed)
    updateMemoryFields()
    queueSave({ minMemory: state.settings.minMemory })
  })

  dom.windowWidth.addEventListener('change', () => saveNumberField(dom.windowWidth, 'windowWidth', 854, 3840))
  dom.windowHeight.addEventListener('change', () => saveNumberField(dom.windowHeight, 'windowHeight', 480, 2160))
  if (dom.collapseDelay) {
    dom.collapseDelay.addEventListener('change', () => saveNumberField(dom.collapseDelay, 'collapseDelay', 0, 60))
  }

  dom.fullscreen.addEventListener('change', () => {
    state.settings.fullscreen = dom.fullscreen.checked
    queueSave({ fullscreen: dom.fullscreen.checked })
  })

  dom.gameChinese.addEventListener('change', () => {
    state.settings.gameChinese = dom.gameChinese.checked
    queueSave({ gameChinese: dom.gameChinese.checked })
  })

  dom.javaSegments.forEach((button) => {
    button.addEventListener('click', () => {
      const mode = button.dataset.javaMode
      state.settings.javaMode = mode
      dom.javaSegments.forEach((segment) => segment.classList.toggle('active', segment === button))
      dom.javaManualField.hidden = mode !== 'manual'
      queueSave({ javaMode: mode })
    })
  })

  dom.browseJava.addEventListener('click', async () => {
    try {
      const file = await invoke(api.chooseJava())
      if (!file) return
      dom.javaPath.value = file
      state.settings.javaPath = file
      queueSave({ javaPath: file })
    } catch (error) {
      toast(error.message, 'error')
    }
  })

  dom.javaPath.addEventListener('input', () => {
    state.settings.javaPath = dom.javaPath.value.trim()
    queueSave({ javaPath: state.settings.javaPath })
  })

  dom.jvmArgs.addEventListener('input', () => {
    state.settings.jvmArgs = dom.jvmArgs.value
    queueSave({ jvmArgs: dom.jvmArgs.value })
  })

  dom.downloadSource.addEventListener('change', () => {
    state.settings.downloadSource = dom.downloadSource.value.trim()
    queueSave({ downloadSource: state.settings.downloadSource })
  })

  if (dom.curseForgeApiKey) {
    dom.curseForgeApiKey.addEventListener('change', () => {
      state.settings.curseForgeApiKey = dom.curseForgeApiKey.value.trim()
      queueSave({ curseForgeApiKey: state.settings.curseForgeApiKey })
    })
  }

  for (const id of ['isolationMode']) {
    dom[id].addEventListener('change', () => {
      state.settings[id] = dom[id].value
      queueSave({ [id]: dom[id].value })
      // 隔离策略决定 mods 装到哪儿，立刻重算内容页
      state.mods.loadedKey = ''
      loadModsPage().catch(() => {})
      renderInstalledVersions().catch(() => {})
    })
  }
}

function bindDirectorySettings() {
  dom.gameDirInput.addEventListener('input', () => {
    state.gameDirDirty = true
    setDirectoryFeedback('')
  })

  dom.gameDirInput.addEventListener('keydown', (event) => {
    if (event.key !== 'Enter') return
    event.preventDefault()
    applyGameDirectory(dom.gameDirInput.value)
  })

  dom.browseGameDir.addEventListener('click', async () => {
    try {
      const directory = await invoke(api.chooseGameDir())
      if (!directory) return
      dom.gameDirInput.value = directory
      state.gameDirDirty = true
      setDirectoryFeedback('已选择目录，点击「应用目录」生效。')
    } catch (error) {
      setDirectoryFeedback(error.message, 'error')
      toast(error.message, 'error')
    }
  })

  dom.applyGameDir.addEventListener('click', () => applyGameDirectory(dom.gameDirInput.value))
  dom.resetGameDir.addEventListener('click', () => {
    dom.gameDirInput.value = ''
    state.gameDirDirty = true
    applyGameDirectory('')
  })
}

async function applyGameDirectory(value) {
  if (state.launch.status !== 'idle') {
    setDirectoryFeedback('游戏正在启动或运行中，暂时不能修改游戏目录。', 'error')
    return
  }

  const resetToDefault = !String(value || '').trim()
  setDirectoryBusy(true)
  setDirectoryFeedback(resetToDefault ? '正在恢复默认目录…' : '正在切换目录…')

  try {
    const result = await invoke(api.setGameDir(String(value || '').trim()))
    state.settings = { ...state.settings, ...result.settings }
    state.appInfo = result.appInfo
    state.gameDirDirty = false
    resetModsForGameDir()
    updateSettingsMeta()
    updateHomeVersion()
    setDirectoryFeedback(
      resetToDefault ? '已恢复默认目录；旧目录中的文件没有移动。' : '目录已切换；旧目录中的文件没有移动。',
      'ok'
    )
    toast(resetToDefault ? '已恢复默认游戏目录' : '游戏目录已更新')
    loadVersions(false).catch(() => {})
  } catch (error) {
    setDirectoryFeedback(error.message, 'error')
    toast(error.message, 'error')
  } finally {
    setDirectoryBusy(false)
  }
}

function setDirectoryBusy(busy) {
  dom.gameDirInput.readOnly = busy
  dom.browseGameDir.disabled = busy
  dom.applyGameDir.disabled = busy
  dom.resetGameDir.disabled = busy
}

function setDirectoryFeedback(text, kind = '') {
  dom.gameDirFeedback.textContent = text
  dom.gameDirFeedback.className = `directory-feedback ${kind}`.trim()
}

function resetModsForGameDir() {
  state.mods.requestSeq += 1
  state.mods.loading = false
  state.mods.results = []
  state.mods.total = 0
  state.mods.query = ''
  state.mods.targetKey = ''
  state.mods.loadedKey = ''
  state.mods.error = ''
  state.mods.installed = []
  state.mods.local = []
  state.mods.installedLoading = false
  state.mods.installing.clear()
}

function bindAppearance() {
  dom.uiScale.addEventListener('input', () => {
    const value = Number(dom.uiScale.value)
    state.settings.uiScale = value
    dom.uiScaleValue.textContent = `${value}%`
    updateRangeFill(dom.uiScale)
    invoke(api.setUiScale(value)).catch((error) => toast(error.message, 'error'))
    queueSave({ uiScale: value })
  })

  dom.fontScale.addEventListener('input', () => {
    const value = Number(dom.fontScale.value)
    state.settings.fontScale = value
    dom.fontScaleValue.textContent = `${value}%`
    updateRangeFill(dom.fontScale)
    applyAppearanceSettings()
    queueSave({ fontScale: value })
  })

  dom.themeSwatches.forEach((swatch) => {
    swatch.addEventListener('click', () => {
      setAccentColor(swatch.dataset.accent, true)
    })
  })

  dom.accentColor.addEventListener('input', () => {
    setAccentColor(dom.accentColor.value, false)
  })
  dom.accentColor.addEventListener('change', () => {
    setAccentColor(dom.accentColor.value, true)
  })

  dom.themeModeButtons.forEach((button) => {
    button.addEventListener('click', () => {
      const mode = button.dataset.themeMode === 'light' ? 'light' : 'dark'
      state.settings.themeMode = mode
      applyAppearanceSettings()
      queueSave({ themeMode: mode })
    })
  })
}

function setAccentColor(color, persist) {
  if (!/^#[0-9a-fA-F]{6}$/.test(String(color))) return
  state.settings.accentColor = color.toLowerCase()
  applyThemeColor(state.settings.accentColor)
  if (persist) queueSave({ accentColor: state.settings.accentColor })
}

function saveNumberField(input, key, min, max) {
  const raw = Number(input.value)
  const value = Number.isFinite(raw) ? Math.min(max, Math.max(min, Math.round(raw))) : state.settings[key]
  input.value = String(value)
  state.settings[key] = value
  queueSave({ [key]: value })
}

function bindAccount() {
  dom.closeAccountModal.addEventListener('click', closeAccountModal)
  dom.uploadSkin.addEventListener('click', handleUploadSkin)
  document.querySelectorAll('[data-skin-preset]').forEach((button) => {
    button.addEventListener('click', () => chooseSkinModel(button.dataset.skinPreset))
  })
  dom.clearSkin.addEventListener('click', handleClearSkin)
  dom.accountModal.addEventListener('click', (event) => {
    if (event.target === dom.accountModal) closeAccountModal()
  })
  dom.authTabs.forEach((tab) => {
    tab.addEventListener('click', () => {
      if (!state.loginBusy) switchAuthTab(tab.dataset.authTab)
    })
  })
  dom.offlineLoginButton.addEventListener('click', handleOfflineLogin)
  dom.microsoftLoginButton.addEventListener('click', handleMicrosoftLogin)
  dom.yggdrasilLoginButton.addEventListener('click', handleYggdrasilLogin)
  dom.usernameInput.addEventListener('keydown', (event) => {
    if (event.key === 'Enter') handleOfflineLogin()
  })
  dom.yggdrasilPassword.addEventListener('keydown', (event) => {
    if (event.key === 'Enter') handleYggdrasilLogin()
  })
}

function bindLogs() {
  dom.copyLogs.addEventListener('click', copyLogs)
  dom.clearLogs.addEventListener('click', clearLogs)
  dom.openLatestLog.addEventListener('click', () => openPath('latest-log'))
}

function bindHud() {
  dom.hudCollapse.addEventListener('click', collapseHud)
  dom.hudHide.addEventListener('click', collapseHud)
  dom.hudPill.addEventListener('click', () => {
    dom.hudPill.hidden = true
    dom.launchHud.hidden = false
    state.launch.hudCollapsed = false
  })
  dom.hudLogs.addEventListener('click', () => navigate('logs'))
  dom.hudRetry.addEventListener('click', () => {
    dom.launchHud.hidden = true
    dom.hudPill.hidden = true
    handleLaunch()
  })
}

function bindKeyboard() {
  document.addEventListener('keydown', (event) => {
    // F11 toggles window fullscreen, matching the native Windows shortcut.
    if (event.key === 'F11') {
      event.preventDefault()
      toggleFullScreen().catch(() => {})
      return
    }
    if (event.key === 'Escape') {
      if (state.fullScreen) {
        event.preventDefault()
        toggleFullScreen().catch(() => {})
        return
      }
      if (!dom.accountModal.hidden) closeAccountModal()
      return
    }

    if (event.key !== 'Enter') return
    if (!dom.accountModal.hidden) return
    const tag = document.activeElement?.tagName
    if (tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'BUTTON' || tag === 'SELECT') return
    if (state.page !== 'home') return
    handleLaunch()
  })
}

function subscribeGameEvents() {
  api.onGameEvent(({ type, data }) => {
    if (type === 'state') {
      handleGameState(data)
    } else if (type === 'phase') {
      handleGamePhase(data)
    } else if (type === 'progress') {
      // 带 taskId 的是任务型下载（版本安装 / 模组 / 整合包 / 启动），只更新对应任务行；
      // 只有真正在启动游戏时才去改"启动"相关的全局状态。
      // 以前不分流，装完整合包后左侧栏会一直停在"下载游戏文件 / 获取文件"。
      if (data && data.taskId) {
        const taskId = String(data.taskId).startsWith('launch') ? 'launch' : data.taskId
        applyProgressToTask(taskId, data)
        if (taskId === 'launch') handleGameProgress(data)
      } else if (state.launch.status === 'launching') {
        handleGameProgress(data)
      }
    } else if (type === 'log') {
      appendLog(data.level || 'INFO', data.message || '', data.time)
    } else if (type === 'error') {
      handleGameError(data)
      if (state.downloads.has('launch')) finishDownloadTask('launch', 'error')
    } else if (type === 'crash') {
      handleGameCrash(data)
    } else if (type === 'cancelled') {
      handleGameCancelled(data)
      finishDownloadTask('launch', 'cancelled')
    } else if (type === 'closed') {
      handleGameClosed(data)
    }
  })
}

/* -------------------------------------------------------------------------- */
/* Boot                                                                        */
/* -------------------------------------------------------------------------- */

function setBoot(percent, text) {
  dom.bootBar.style.width = `${Math.min(100, Math.max(0, percent))}%`
  if (text) dom.bootText.textContent = text
}

function hideBoot() {
  dom.bootScreen.classList.add('hidden')
}

function showBootError(error) {
  dom.bootBar.style.width = '100%'
  dom.bootBar.style.background = 'linear-gradient(90deg, #b94d4d, #ff8585)'
  dom.bootText.textContent = error?.message || '启动器初始化失败'
  dom.bootText.style.color = '#ffbaba'
  dom.bootRetry.hidden = false
  dom.bootRetry.onclick = () => location.reload()
  appendLog('ERROR', `启动器初始化失败：${error?.message || error}`)
}

/* -------------------------------------------------------------------------- */
/* Navigation                                                                  */
/* -------------------------------------------------------------------------- */

/**
 * 下载页的三视图切换：download（游戏版本）/ installed（本机已装）/ content（模组、资源包、光影包）。
 * 原来模组工坊是独立一级导航，现在并进下载页；保留 data-page="mods" 的旧入口以防外部链接失效。
 */
function switchDownloadTab(tab, options = {}) {
  const target = ['download', 'installed', 'content'].includes(tab) ? tab : 'download'
  state.downloadTab = target

  document.querySelectorAll('[data-download-tab]').forEach((button) => {
    button.classList.toggle('active', button.dataset.downloadTab === target)
  })
  document.querySelectorAll('[data-download-pane]').forEach((pane) => {
    pane.classList.toggle('active', pane.dataset.downloadPane === target)
  })

  if (options.silent) return
  // 「游戏版本」页只对应官方版本。若当前选中的是本机实例（从「已安装」页点过来的），
  // 切回来时把选中项换回当前使用的官方版本，右侧保持标准的下载面板。
  if (target === 'download') {
    const current = state.versions.find((v) => v.id === state.pendingVersion)
    if (current?.local) {
      const active = state.versions.find(
        (v) => v.id === getActiveVersion() && !v.local
      )
      state.pendingVersion = active ? active.id : ''
      state.pendingLoader = 'vanilla'
      if (state.pendingVersion) selectVersion(state.pendingVersion, { scroll: false })
      else {
        renderVersionList()
        updateVersionDetail()
      }
    }
  }
  if (target === 'installed') renderInstalledVersions()
  if (target === 'content') {
    // 实际函数名是 loadModsPage；之前这里写成 renderModsPage，
    // typeof 判空让调用被静默跳过，表现为内容页永远空白。
    if (typeof loadModsPage === 'function') loadModsPage().catch(() => {})
  }
}

/**
 * 内容类型切换：模组 / 资源包 / 光影包。
 * 三者共用 Modrinth 搜索，只是 project_type 不同；光影包和资源包与加载器无关，
 * 所以切到这两类时把加载器过滤重置为"不限"。
 */
function setContentType(type) {
  const target = ['mod', 'resourcepack', 'shader', 'modpack'].includes(type) ? type : 'mod'
  state.mods.projectType = target
  state.mods.loadedKey = ''
  state.mods.results = []
  state.mods.page = 1

  document.querySelectorAll('[data-content-type]').forEach((button) => {
    button.classList.toggle('active', button.dataset.contentType === target)
  })

  if (dom.contentLoader) {
    // 资源包/光影包/整合包不吃加载器过滤
    dom.contentLoader.disabled = target !== 'mod'
    if (target !== 'mod') {
      dom.contentLoader.value = 'vanilla'
      state.mods.loader = 'vanilla'
    }
  }
  if (dom.modSearchInput) {
    dom.modSearchInput.placeholder =
      target === 'resourcepack' ? '搜索 Modrinth 资源包…'
      : target === 'shader' ? '搜索 Modrinth 光影包…'
      : target === 'modpack' ? '搜索 Modrinth 整合包…'
      : '搜索 Modrinth 模组…'
  }
  if (dom.modsHeading) {
    dom.modsHeading.textContent =
      target === 'resourcepack' ? '资源包下载'
      : target === 'shader' ? '光影包下载'
      : target === 'modpack' ? '整合包'
      : '模组下载'
  }
  if (typeof loadModsPage === 'function') loadModsPage()
}

/** 用已安装版本填充"游戏版本 / 安装到实例"两个下拉框。 */
function populateContentTargets() {
  const installed = state.versions.filter((item) => item.installed || item.local)
  const activeId = getActiveVersion()

  // 版本清单还没回来时不要清空下拉框，否则会闪一下"无已安装版本"
  if (!installed.length && state.versions.length === 0) return

  if (dom.contentGameVersion) {
    const frag = document.createDocumentFragment()
    const seen = new Set()
    for (const item of installed) {
      // 加载器派生实例的项目里，游戏版本取前缀（1.21.1-fabric-x → 1.21.1）
      const match = /^(.+?)-(fabric|forge|neoforge)-(.+)$/.exec(item.id)
      const base = match ? match[1] : item.id
      if (seen.has(base)) continue
      seen.add(base)
      const option = document.createElement('option')
      option.value = base
      option.textContent = base
      frag.append(option)
    }
    if (!frag.childNodes.length) {
      const option = document.createElement('option')
      option.value = ''
      option.textContent = '（本机无已安装版本）'
      frag.append(option)
    }
    dom.contentGameVersion.replaceChildren(frag)

    // 保持用户已选；否则默认跟随当前使用版本
    const current = state.mods.gameVersion
    const exists = current && Array.from(dom.contentGameVersion.options).some((o) => o.value === current)
    if (!exists) {
      const active = state.versions.find((item) => item.id === activeId)
      const activeBase = active
        ? (/^(.+?)-(fabric|forge|neoforge)-(.+)$/.exec(active.id)?.[1] || active.id)
        : ''
      const pick = Array.from(dom.contentGameVersion.options).find((o) => o.value === activeBase)
      state.mods.gameVersion = pick ? pick.value : (dom.contentGameVersion.options[0]?.value || '')
    }
    dom.contentGameVersion.value = state.mods.gameVersion
  }

  if (dom.contentInstallTarget) {
    const frag = document.createDocumentFragment()
    const auto = document.createElement('option')
    auto.value = ''
    auto.textContent =
      state.settings?.isolationMode === 'off'
        ? '自动：共用 mods（当前不隔离）'
        : '自动：按所选版本与加载器'
    frag.append(auto)
    for (const item of installed) {
      const option = document.createElement('option')
      option.value = item.id
      option.textContent = item.id
      frag.append(option)
    }
    dom.contentInstallTarget.replaceChildren(frag)
    dom.contentInstallTarget.value = state.mods.installTarget || ''
  }

  if (dom.contentLoader) {
    dom.contentLoader.value = state.mods.loader || state.settings?.loader || 'vanilla'
    state.mods.loader = dom.contentLoader.value
    dom.contentLoader.disabled = (state.mods.projectType || 'mod') !== 'mod'
  }
}

/** 已安装视图：只列本机 versions/ 下的版本（含 Fabric 等加载器实例）。 */async function renderInstalledVersions() {
  if (!dom.installedList) return
  dom.installedSummary.textContent = '正在扫描…'
  dom.installedList.replaceChildren()

  let list = []
  try {
    const payload = await invoke(api.getVersions(false))
    list = state.versions.filter((item) => item.installed || item.local)
  } catch (error) {
    dom.installedSummary.textContent = `扫描失败：${error.message}`
    return
  }

  if (!list.length) {
    dom.installedSummary.textContent = '本机还没有安装任何游戏版本'
    const empty = document.createElement('div')
    empty.className = 'installed-empty'
    empty.textContent = '去「下载」标签页安装一个版本吧。'
    dom.installedList.replaceChildren(empty)
    return
  }

  dom.installedSummary.textContent = `共 ${list.length} 个已安装版本`
  const fragment = document.createDocumentFragment()
  for (const item of list) {
    // 每行套一层容器：改图标展开的选择器挂在行下面，别挤进按钮组
    const block = document.createElement('div')
    block.className = 'installed-block'
    const row = document.createElement('article')
    row.className = 'installed-row'

    const main = document.createElement('div')
    main.className = 'installed-main'

    // 图标跟着版本走：安装前在详情里挑的方块头像 / 上传的 PNG 都存在版本 meta 里
    const icon = document.createElement('div')
    icon.className = 'installed-icon'
    fillVersionIcon(icon, item)

    const copy = document.createElement('div')
    copy.className = 'installed-text'
    const title = document.createElement('strong')
    // 自定义名只在这个视图里生效：下载页永远显示官方版本号，
    // 改了名要能在这里看见，否则改名等于没地方体现。
    title.textContent = item.displayName || item.id
    const meta = document.createElement('span')
    const identity = versionIdentity(item) + isolationSuffix(item)
    meta.textContent = item.displayName
      ? `${item.id} · ${identity}`
      : identity
    copy.append(title, meta)
    main.append(icon, copy)

    const actions = document.createElement('div')
    actions.className = 'installed-actions'

    const isActiveVersion = item.id === getActiveVersion()

    const useBtn = document.createElement('button')
    useBtn.className = 'ghost-btn small'
    if (isActiveVersion) {
      // 选中的那个版本反色填满，比灰按钮上的"当前使用"一眼就能看出来
      useBtn.classList.add('in-use')
      useBtn.textContent = '当前使用'
      useBtn.disabled = true
      useBtn.title = '启动器和「开始游戏」按钮默认启动这个版本'
    } else {
      useBtn.textContent = '使用'
    }
    useBtn.addEventListener('click', async () => {
      try {
        await invoke(api.saveSettings({ version: item.id }))
        state.settings.version = item.id
        updateHomeVersion()
        renderInstalledVersions()
        // 下载列表里的「当前」标记也要跟着走，否则切完版本那边还停在旧的一行
        renderVersionList()
        toast(`已切换到 ${item.id}`, 'success')
      } catch (error) {
        toast(error.message, 'error')
      }
    })

    // 改名：标题就地变成输入框，回车保存、Esc 取消，不弹窗
    const renameBtn = document.createElement('button')
    renameBtn.className = 'ghost-btn small'
    renameBtn.textContent = '改名'
    renameBtn.title = '给这个版本起个自己的名字（只影响显示，不动文件夹）'
    renameBtn.addEventListener('click', () => {
      if (copy.querySelector('.installed-rename')) return
      const input = document.createElement('input')
      input.className = 'installed-rename'
      input.maxLength = 48
      input.placeholder = item.id
      input.value = item.displayName || ''
      copy.replaceChildren(input)
      input.focus()
      input.select()
      let settled = false
      const finish = async (save) => {
        if (settled) return
        settled = true
        const name = save ? input.value.trim() : (item.displayName || '')
        if (!save || name === (item.displayName || '')) {
          renderInstalledVersions().catch(() => {})
          return
        }
        try {
          await invoke(api.renameVersion(item.id, name))
          const target = state.versions.find((v) => v.id === item.id)
          if (target) target.displayName = name
          renderVersionList()
          await renderInstalledVersions()
          updateHomeVersion()
          toast(name ? `已改名为 ${name}` : `已恢复显示 ${item.id}`, 'success')
        } catch (error) {
          toast(error.message, 'error')
          renderInstalledVersions().catch(() => {})
        }
      }
      input.addEventListener('keydown', (event) => {
        if (event.key === 'Enter') {
          event.preventDefault()
          input.blur()
        } else if (event.key === 'Escape') {
          event.preventDefault()
          finish(false)
        }
      })
      input.addEventListener('blur', () => finish(true))
    })

    // 改图标：行下面展开内置方块 + 上传 PNG
    const iconBtn = document.createElement('button')
    iconBtn.className = 'ghost-btn small'
    iconBtn.textContent = '改图标'
    iconBtn.title = '换这个版本在列表里显示的图标'
    iconBtn.addEventListener('click', () => {
      const opened = block.querySelector('.installed-icon-picker')
      if (opened) {
        opened.remove()
        iconBtn.classList.remove('in-use')
        return
      }
      const picker = document.createElement('div')
      picker.className = 'installed-icon-picker'
      const applyKey = async (key) => {
        try {
          await invoke(api.renameVersion(item.id, undefined, key))
          const target = state.versions.find((v) => v.id === item.id)
          if (target) target.icon = key
          renderVersionList()
          await renderInstalledVersions()
          toast('图标已更新', 'success')
        } catch (error) {
          toast(error.message, 'error')
        }
      }
      const currentKey = item.icon || defaultVersionIcon(item)
      for (const key of IMAGE_ICON_ORDER) {
        const button = document.createElement('button')
        button.type = 'button'
        button.className = 'icon-choice'
        if (key === currentKey) button.classList.add('active')
        button.title = IMAGE_ICONS[key].label
        button.innerHTML = imageIconTag(key)
        button.addEventListener('click', () => applyKey(key))
        picker.append(button)
      }
      const upload = document.createElement('button')
      upload.type = 'button'
      upload.className = 'ghost-btn small'
      upload.textContent = '上传 PNG'
      upload.addEventListener('click', async () => {
        try {
          const result = await invoke(api.setVersionIcon(item.id))
          if (result?.cancelled) return
          const target = state.versions.find((v) => v.id === item.id)
          if (target) target.icon = 'custom'
          renderVersionList()
          await renderInstalledVersions()
          toast('图标已更新', 'success')
        } catch (error) {
          toast(error.message, 'error')
        }
      })
      picker.append(upload)
      block.append(picker)
      iconBtn.classList.add('in-use')
    })

    const folderBtn = document.createElement('button')
    folderBtn.className = 'ghost-btn small'
    folderBtn.textContent = '打开文件夹'
    folderBtn.addEventListener('click', () => {
      invoke(api.openVersionFolder(item.id)).catch((error) => toast(error.message, 'error'))
    })

    const repairBtn = document.createElement('button')
    repairBtn.className = 'ghost-btn small'
    repairBtn.textContent = '校验修补'
    repairBtn.addEventListener('click', async () => {
      repairBtn.disabled = true
      repairBtn.textContent = '校验中…'
      try {
        const result = await invoke(api.verifyFiles(item.id))
        const remaining = result?.remaining ?? 0
        if (remaining > 0) toast(`仍有 ${remaining} 个文件缺失，请检查网络后重试`, 'error')
        else toast(`已校验 ${item.id}，文件完整`, 'success')
        await loadVersions(true).catch(() => {})
        renderInstalledVersions()
      } catch (error) {
        toast(error.message, 'error')
      } finally {
        repairBtn.disabled = false
        repairBtn.textContent = '校验修补'
      }
    })

    const delBtn = document.createElement('button')
    delBtn.className = 'ghost-btn small danger'
    delBtn.textContent = '删除'
    delBtn.addEventListener('click', async () => {
      if (!window.confirm(`确定删除版本 ${item.id}？该操作不可撤销。`)) return
      try {
        try {
          await invoke(api.deleteVersion(item.id))
        } catch (error) {
          // 父版本被实例继承：问一句要不要连实例一起删，而不是直接把人堵回来
          if (!/继承自/.test(error.message)) throw error
          const again = window.confirm(
            `${error.message}\n\n是否把这些实例一并删除？删除后它们里面的模组和存档也会一起没。`
          )
          if (!again) return
          await invoke(api.deleteVersion(item.id, true))
        }
        await loadVersions(true)
        renderInstalledVersions()
        toast(`已删除 ${item.id}`, 'success')
      } catch (error) {
        toast(error.message, 'error')
      }
    })

    // 内容管理：在这个版本下面就地展开它自己的模组 / 资源包 / 光影包
    const contentBtn = document.createElement('button')
    contentBtn.className = 'ghost-btn small'
    contentBtn.textContent = '内容'
    contentBtn.title = '管理这个版本的模组、资源包与光影包'
    const contentPanel = document.createElement('div')
    contentPanel.className = 'installed-content'
    contentPanel.hidden = true
    contentBtn.addEventListener('click', () =>
      toggleInlineContent(contentBtn, item, contentPanel)
    )

    actions.append(useBtn, contentBtn, renameBtn, iconBtn, folderBtn, repairBtn, delBtn)
    row.append(main, actions)
    block.append(row, contentPanel)
    fragment.append(block)
  }
  dom.installedList.replaceChildren(fragment)
}

/* -------------------------------------------------------------------------- */
/* 已安装页内嵌的内容管理                                                       */
/* -------------------------------------------------------------------------- */

const INLINE_CONTENT_TYPES = [
  { type: 'mod', label: '模组' },
  { type: 'resourcepack', label: '资源包' },
  { type: 'shader', label: '光影包' }
]

/** 点「内容」按钮：就地展开/收起，第一次展开时才去读目录。 */
async function toggleInlineContent(button, version, panel) {
  const willOpen = panel.hidden
  panel.hidden = !willOpen
  button.classList.toggle('is-open', willOpen)
  if (!willOpen) return
  if (!panel.dataset.ready) {
    panel.dataset.ready = '1'
    panel.dataset.type = 'mod'
    buildInlineContentShell(panel, version)
  }
  await refreshInlineContent(panel, version)
}

function buildInlineContentShell(panel, version) {
  const head = document.createElement('div')
  head.className = 'installed-content-head'

  const tabs = document.createElement('div')
  tabs.className = 'installed-content-tabs'
  for (const entry of INLINE_CONTENT_TYPES) {
    const tab = document.createElement('button')
    tab.type = 'button'
    tab.className = 'ghost-btn tiny'
    tab.dataset.contentType = entry.type
    tab.textContent = entry.label
    tab.addEventListener('click', () => {
      if (panel.dataset.type === entry.type) return
      panel.dataset.type = entry.type
      syncInlineContentTabs(panel)
      refreshInlineContent(panel, version)
    })
    tabs.append(tab)
  }

  const hint = document.createElement('span')
  hint.className = 'installed-content-hint'
  hint.textContent = version.id
  hint.title = '内容目录：versions/' + version.id

  const body = document.createElement('div')
  body.className = 'installed-content-body'

  head.append(tabs, hint)
  panel.append(head, body)
  syncInlineContentTabs(panel)
}

function syncInlineContentTabs(panel) {
  for (const tab of panel.querySelectorAll('[data-content-type]')) {
    tab.classList.toggle('active', tab.dataset.contentType === panel.dataset.type)
  }
}

/** 读这个版本对应目录里的内容，渲染成「状态 + 启用/禁用 + 删除」。 */
async function refreshInlineContent(panel, version) {
  const body = panel.querySelector('.installed-content-body')
  if (!body) return
  const projectType = panel.dataset.type || 'mod'
  const frag = document.createDocumentFragment()
  for (let i = 0; i < 2; i++) {
    const skeleton = document.createElement('div')
    skeleton.className = 'installed-skeleton'
    frag.append(skeleton)
  }
  body.replaceChildren(frag)

  let data = null
  try {
    data = await invoke(api.listLocalContent({ projectType, targetVersionId: version.id }))
  } catch (error) {
    body.replaceChildren(createModsEmpty('无法读取内容目录', error.message))
    return
  }

  // 用户可能已经切到别的类型了：拿回来的结果对不上就丢弃
  if ((panel.dataset.type || 'mod') !== projectType) return

  const items = Array.isArray(data?.items) ? data.items : []
  if (!items.length) {
    const label = INLINE_CONTENT_TYPES.find((entry) => entry.type === projectType)?.label || '内容'
    const empty = createModsEmpty(
      `这个版本还没有${label}`,
      `去「内容」标签页搜索安装，装好会出现在这里。`
    )
    empty.classList.add('small')
    body.replaceChildren(empty)
    return
  }

  const list = document.createDocumentFragment()
  for (const item of items) {
    list.append(buildInlineContentRow(panel, version, projectType, item))
  }
  body.replaceChildren(list)
}

function buildInlineContentRow(panel, version, projectType, item) {
  const row = document.createElement('div')
  row.className = 'installed-item content-row'
  if (item.disabled) row.classList.add('is-disabled')

  const mark = document.createElement('span')
  mark.className = 'installed-mark'
  mark.innerHTML = '<svg><use href="#i-package"></use></svg>'

  const copy = document.createElement('div')
  copy.className = 'installed-copy'
  const name = document.createElement('strong')
  name.textContent = item.name
  name.title = item.fileName || item.name
  const meta = document.createElement('span')
  const bits = [formatBytes(item.size)]
  if (item.loader) bits.push(loaderDisplay(item.loader))
  if (item.scope === 'shared') bits.push('公共目录')
  if (projectType === 'shader' ? !item.selected : item.disabled) bits.push('未启用')
  meta.textContent = bits.filter(Boolean).join(' · ')
  copy.append(name, meta)

  const actions = document.createElement('div')
  actions.className = 'content-actions'

  const toggle = document.createElement('button')
  toggle.type = 'button'
  toggle.className = 'ghost-btn tiny'
  toggle.textContent =
    projectType === 'shader' ? (item.selected ? '取消' : '使用') : item.enabled ? '禁用' : '启用'
  toggle.addEventListener('click', async () => {
    toggle.disabled = true
    try {
      await invoke(
        api.setContentEnabled({
          projectType,
          targetVersionId: version.id,
          name: item.name,
          enabled: !item.enabled
        })
      )
      await refreshInlineContent(panel, version)
    } catch (error) {
      toggle.disabled = false
      toast(`操作失败：${error.message}`, 'error')
    }
  })

  const remove = document.createElement('button')
  remove.type = 'button'
  remove.className = 'ghost-btn tiny danger'
  remove.textContent = '删除'
  remove.addEventListener('click', async () => {
    const label = INLINE_CONTENT_TYPES.find((entry) => entry.type === projectType)?.label || '内容'
    if (!window.confirm(`确定删除这个${label}吗？\n${item.name}\n\n文件会直接从磁盘删除，不能恢复。`)) {
      return
    }
    remove.disabled = true
    try {
      await invoke(
        api.removeContent({ projectType, targetVersionId: version.id, names: [item.name] })
      )
      await refreshInlineContent(panel, version)
    } catch (error) {
      remove.disabled = false
      toast(`删除失败：${error.message}`, 'error')
    }
  })

  actions.append(toggle, remove)
  row.append(mark, copy, actions)
  return row
}

function navigate(page) {
  if (!PAGE_TITLES[page]) return
  state.page = page
  if (page === 'versions' && !state.pendingVersion) {
    // 只从"已安装"的官方版本里挑默认选中项；本机实例归「已安装」视图管。
    // 原来会退回到 state.versions[0]（官方清单第一条，比如 26.3），
    // 结果本机什么都没装却显示成选中了 26.3。
    const installed = state.versions.filter((item) => item.installed && !item.local)
    const activeId = getActiveVersion()
    const preferred = installed.some((item) => item.id === activeId)
      ? activeId
      : installed[0]?.id || ''
    state.pendingVersion = preferred
    if (state.pendingVersion) selectVersion(state.pendingVersion, { scroll: false })
    else updateVersionDetail()
  }

  dom.pages.forEach((panel) => panel.classList.toggle('active', panel.dataset.pagePanel === page))
  dom.navItems.forEach((item) => item.classList.toggle('active', item.dataset.page === page))
  dom.pageTitle.textContent = PAGE_TITLES[page]

  if (page === 'versions') {
    // 进下载页默认停在上次用的视图；没有就停在「下载」
    switchDownloadTab(state.downloadTab || 'download', { silent: true })
  }
  if (page === 'mods') {
    navigate('versions')
    switchDownloadTab('content')
    return
  }

  if (page === 'logs') {
    dom.logLiveDot.hidden = true
    if (!dom.launchHud.hidden) collapseHud()
    requestAnimationFrame(() => {
      dom.logConsole.scrollTop = dom.logConsole.scrollHeight
    })
  }

  if (page === 'versions') {
    renderVersionList()
    requestAnimationFrame(scrollPendingVersionIntoView)
  }

  if (page === 'mods') loadModsPage()

  if (page === 'settings') updateSettingsMeta()

  document.getElementById('mainScroll').scrollTo({ top: 0, behavior: 'smooth' })
}

function scrollPendingVersionIntoView() {
  if (!state.pendingVersion) return
  const item = Array.from(dom.versionList.querySelectorAll('[data-version]')).find(
    (node) => node.dataset.version === state.pendingVersion
  )
  item?.scrollIntoView({ block: 'nearest' })
}

/* -------------------------------------------------------------------------- */
/* Versions                                                                    */
/* -------------------------------------------------------------------------- */

async function loadVersions(force = false) {
  if (state.versionsLoading) return
  // 刷新失败时用它兜底：一次网络抖动不该把已经能用的列表变成空白
  const previous = state.versions
  state.versionsLoading = true
  setRefreshing(true)
  setSync('loading', force ? '正在刷新版本清单' : '正在同步版本清单')

  try {
    // 给版本清单请求加 20s 上限：网络不通或镜像抽风时，不能让启动界面一直
    // 停在"正在同步版本清单"。超时后走错误分支，保留上一份清单或显示错误态，
    // 用户可以点"刷新清单"重试。
    const data = await withTimeout(invoke(api.getVersions(Boolean(force))), 20000)
    const next = data.versions || []
    // 先判空再落地：直接赋值会把上一份好数据覆盖成空，列表当场变白
    if (!next.length) throw new Error(data.error || '版本清单为空')
    state.versions = next
    state.latest = data.latest || { release: '', snapshot: '' }
    state.versionsSource = data.source || 'network'
    state.versionsError = data.error || ''

    // 注意：这里原来会在 settings.version 缺失时自动写入 latest.release，
    // 结果一台什么都没装的机器还没选版本就被"自动选中"了官方最新版（26.3），
    // 界面上显示成"当前版本 26.3"。版本必须由用户自己选，所以不做任何自动回填。

    if (!state.pendingVersion || !state.versions.some((version) => version.id === state.pendingVersion)) {
      // 只认已安装的版本；一个都没装就保持"未选中"状态，
      // 不再退回到官方清单第一条（那会让人以为已经选好了 26.3）。
      // 只认已安装的官方版本；下载页右侧永远对应官方游戏版本，
      // 本机实例的详情在「已安装」视图里看。
      const installed = state.versions.filter((v) => v.installed && !v.local)
      const activeId = getActiveVersion()
      state.pendingVersion = installed.some((v) => v.id === activeId)
        ? activeId
        : installed[0]?.id || ''
    }
    state.pendingLoader =
      state.pendingVersion === state.settings.version ? state.settings.loader : 'vanilla'

    updateSyncChip()
    renderVersionList()
    if (state.pendingVersion) selectVersion(state.pendingVersion, { scroll: false })
    renderQuickVersions()
    updateHomeVersion()
    updateRuntimeStats()
    refreshHomeLoader()
  } catch (error) {
    // 保留刷新前的清单；只有本来就空才显示整页错误
    state.versions = previous
    state.versionsError = error?.message === 'timeout' ? '网络超时，版本清单未同步' : error.message
    setSync(previous.length ? 'warn' : 'error', '版本清单加载失败')
    if (previous.length) {
      renderVersionList()
      toast(`刷新版本清单失败：${state.versionsError}`, 'error')
    } else {
      renderVersionError(state.versionsError)
      renderQuickError()
    }
    updateHomeVersion()
  } finally {
    state.versionsLoading = false
    setRefreshing(false)
  }
}

function setRefreshing(refreshing) {
  if (dom.homeRefresh) {
    dom.homeRefresh.disabled = refreshing
    dom.homeRefresh.classList.toggle('is-spinning', refreshing)
  }
  dom.versionsRefresh.disabled = refreshing
  dom.versionsRefresh.classList.toggle('is-spinning', refreshing)
}

function setSync(kind, text) {
  state.syncText = text
  if (!dom.syncText || !dom.syncChip) return
  dom.syncText.textContent = text
  const dot = dom.syncChip.querySelector('.status-dot')
  if (!dot) return
  dot.className = 'status-dot'
  if (kind === 'loading') dot.classList.add('busy')
  if (kind === 'warn') dot.classList.add('warn')
  if (kind === 'error') dot.classList.add('error')
}

function updateSyncChip() {
  if (state.versionsSource === 'network' || state.versionsSource === 'memory') {
    setSync('ok', `${state.versions.filter((item) => item.type === 'release').length} 个正式版已同步`)
  } else if (state.versionsSource === 'cache') {
    setSync('warn', '网络不可用 · 使用本地缓存')
  } else if (state.versionsSource === 'fallback') {
    setSync('warn', '离线模式 · 内置版本列表')
  } else {
    setSync('ok', '版本清单已同步')
  }
  if (dom.syncChip) {
    dom.syncChip.title = state.versionsError ? `最近一次同步错误：${state.versionsError}` : ''
  }
}

function getFilteredVersions() {
  // 下载页只列官方版本清单。本机安装出来的实例（含加载器派生版本）属于「已安装」视图，
  // 混进来会让右侧详情变成实例面板，也让人分不清哪些是可以下载的游戏版本。
  let list = state.versions.filter((version) => !version.local)
  if (state.filter === 'release') list = list.filter((version) => version.type === 'release')
  else if (state.filter === 'snapshot') list = list.filter((version) => version.type === 'snapshot')
  else if (state.filter === 'old') {
    list = list.filter((version) => version.type === 'old_beta' || version.type === 'old_alpha')
  }
  if (state.search) {
    list = list.filter((version) => version.id.toLowerCase().includes(state.search))
  }
  return list
}

function renderVersionList() {
  const list = getFilteredVersions()
  dom.versionCount.textContent = `显示 ${Math.min(state.visibleLimit, list.length)} / ${list.length} 个版本`
  dom.loadMoreVersions.hidden = state.visibleLimit >= list.length

  if (!state.versions.length) {
    if (state.versionsError) renderVersionError(state.versionsError)
    return
  }

  if (!list.length) {
    dom.versionList.replaceChildren(createStateBlock('没有匹配的版本', '试试其他关键词或切换版本类型。'))
    return
  }

  const fragment = document.createDocumentFragment()
  for (const version of list.slice(0, state.visibleLimit)) {
    const meta = version.local
      ? { label: '本地', className: 'local' }
      : TYPE_META[version.type] || { label: version.type, className: 'release' }
    const button = document.createElement('button')
    button.type = 'button'
    button.className = 'version-item'
    button.dataset.version = version.id
    button.setAttribute('role', 'option')
    button.setAttribute('aria-selected', version.id === state.pendingVersion ? 'true' : 'false')
    if (version.id === state.pendingVersion) button.classList.add('selected')

    // 下载页统一成"版本目录"样式：不区分装没装，方块占位、类型角标一致，
    // 已安装状态和当前使用只在「已安装」视图里体现。
    const indicator = document.createElement('span')
    indicator.className = 'version-indicator'

    const main = document.createElement('span')
    main.className = 'version-item-main'
    const title = document.createElement('strong')
    // 下载页只认版本号本身，自定义名称留给「已安装」视图
    title.textContent = version.id
    const subtitle = document.createElement('span')
    subtitle.textContent = [versionIdentity(version), formatDate(version.releaseTime)]
      .filter(Boolean)
      .join(' · ')
    main.append(title, subtitle)

    const badge = document.createElement('span')
    badge.className = `type-badge ${meta.className}`
    badge.textContent = meta.label

    button.append(indicator, main, badge)
    fragment.append(button)
  }

  dom.versionList.replaceChildren(fragment)
}

function renderVersionError(message) {
  const block = createStateBlock('无法加载版本清单', message || '请检查网络连接后重试。')
  block.classList.add('list-error')
  const retry = document.createElement('button')
  retry.type = 'button'
  retry.className = 'ghost-btn small'
  retry.textContent = '重新加载'
  retry.addEventListener('click', () => loadVersions(true))
  block.append(retry)
  dom.versionList.replaceChildren(block)
  dom.versionCount.textContent = '0 个版本'
  dom.loadMoreVersions.hidden = true
}

function renderQuickVersions() {
  const releases = state.versions
    .filter((version) => version.type === 'release' && !version.local)
    .slice(0, 4)
  if (!releases.length) {
    renderQuickError()
    return
  }

  const fragment = document.createDocumentFragment()
  for (const version of releases) {
    const button = document.createElement('button')
    button.type = 'button'
    button.className = 'quick-version'
    button.dataset.version = version.id

    const dot = document.createElement('span')
    dot.className = 'dot'
    const name = document.createElement('strong')
    name.textContent = version.id
    name.style.fontWeight = '500'
    const type = document.createElement('span')
    type.className = 'quick-type'
    type.textContent = version.installed ? '已安装' : '正式版'
    if (version.installed) type.classList.add('quick-check')

    button.append(dot, name, type)
    button.addEventListener('click', () => {
      selectVersion(version.id, { scroll: false })
      navigate('versions')
      requestAnimationFrame(() => setTimeout(scrollPendingVersionIntoView, 40))
    })
    fragment.append(button)
  }
  dom.quickVersions.replaceChildren(fragment)
}

function renderQuickError() {
  const empty = document.createElement('div')
  empty.className = 'field-hint'
  empty.textContent = '版本清单暂不可用'
  dom.quickVersions.replaceChildren(empty)
}

function createStateBlock(title, detail) {
  const wrap = document.createElement('div')
  wrap.className = 'list-empty'
  const strong = document.createElement('strong')
  strong.textContent = title
  const span = document.createElement('span')
  span.textContent = detail
  wrap.append(strong, span)
  return wrap
}

function selectVersion(id, { scroll = true } = {}) {
  const version = state.versions.find((item) => item.id === id)
  if (!version) return

  state.pendingVersion = id
  // Independent-instance model: an official version is the vanilla instance itself, a local
  // instance carries its own loader. There is no "temporarily attach a loader" state any more.
  state.pendingLoader = version.local
    ? version.loader || 'vanilla'
    : 'vanilla'
  // Only the applied version remembers an explicitly picked loader build.
  state.pendingLoaderVersion = {}
  state.loaderHistoryOpen = new Set()
  if (!version.local && id === state.settings.version && state.settings.loaderVersion) {
    state.pendingLoaderVersion[state.settings.loader] = state.settings.loaderVersion
  }
  updateVersionDetail()
  renderVersionList()
  if (scroll) requestAnimationFrame(scrollPendingVersionIntoView)
  if (version.local) {
    renderLocalLoader(version)
    updateVersionDetail()
    return
  }
  scheduleLoadPendingLoaders()
}

// Clicking through the version list used to fire four loader-metadata requests (Fabric, Quilt,
// Forge, NeoForge) for every single click. Wait briefly so a quick browse only queries the version
// the player actually stops on.
let loaderDebounceTimer = null
function scheduleLoadPendingLoaders() {
  if (loaderDebounceTimer) clearTimeout(loaderDebounceTimer)
  loaderDebounceTimer = setTimeout(() => {
    loaderDebounceTimer = null
    loadPendingLoaders()
  }, 400)
}

function renderLocalLoader(version) {
  dom.loaderHint.textContent = '使用本地 JSON 内置加载器'
  const note = document.createElement('div')
  note.className = 'loader-local-note'
  const title = document.createElement('strong')
  title.textContent = '本地自定义版本'
  const detail = document.createElement('span')
  detail.textContent = version.baseVersion
    ? `基于 Minecraft ${version.baseVersion}${version.loader && version.loader !== 'vanilla' ? ` · ${loaderDisplay(version.loader)}` : ''}，启动器会直接读取该版本的 JSON。`
    : '无法解析本地实例的原版版本；仍可尝试用完整本地 JSON 启动，但模组筛选和官方兼容校验不可用。'
  note.append(title, detail)
  dom.loaderOptions.replaceChildren(note)
}

/**
 * 下载并安装选中的版本。
 * 用 game_verify 的"校验并修补"链路：它会把该版本缺的 client jar、libraries、
 * assets 全部补齐并写出版本 json，完成后该条目就变成"已安装"，才可以被选择使用。
 */
function updateVersionDetail() {
  // The verify button state depends on the selected version, so refresh it on every detail render
  // (switching versions must never inherit another version's "校验中").
  renderVerifyButton()
  const version = state.versions.find((item) => item.id === state.pendingVersion)
  if (!version) {
    dom.detailVersion.textContent = '选择一个版本'
    dom.detailDate.textContent = '从左侧列表中选择版本，查看安装信息。'
    dom.detailInstalled.hidden = true
    if (dom.downloadVersion) {
      dom.downloadVersion.disabled = true
      dom.downloadVersion.textContent = '下载此版本'
    }
    renderDetailIcon(null)
    if (dom.detailDisplayName) {
      dom.detailDisplayName.value = ''
      delete dom.detailDisplayName.dataset.dirty
    }
    return
  }

  const meta = version.local
    ? { label: '本地', className: 'local' }
    : TYPE_META[version.type] || { label: version.type, className: 'release' }
  // 详情面板的封面大图已移除，类型标签随之不存在
  if (dom.detailType) {
    dom.detailType.className = `type-pill ${meta.className}`
    dom.detailType.textContent = meta.label
  }
  // 下载页只展示"版本本身"：官方条目一律用官方版本号和默认图标，
  // 本机改过的名字/图标只在「已安装」视图里体现。否则点 1.21 却看到自己起的
  // JNTM 和一个自定义图标，会让人以为下错了东西。
  const isLocal = Boolean(version.local)
  dom.detailVersion.textContent = isLocal ? version.displayName || version.id : version.id
  renderDetailIcon(isLocal ? version : { ...version, icon: '' })
  renderIconPicker(isLocal ? version.icon || defaultVersionIcon(version) : DEFAULT_VERSION_ICON)
  if (dom.detailDisplayName) {
    dom.detailDisplayName.value = isLocal ? version.displayName || '' : ''
    delete dom.detailDisplayName.dataset.dirty
  }
  dom.detailInstalled.hidden = !version.installed
  // 标题下方永远显示"真身"：自定义名遮不住它实际是什么版本 + 什么加载器
  dom.detailDate.textContent = versionIdentity(version)

  // 单版本隔离：只对装在本机的版本有意义
  if (dom.detailIsolation) {
    const mode = version.isolation === 'on' || version.isolation === 'off'
      ? version.isolation
      : 'default'
    dom.detailIsolation.value = mode
    dom.detailIsolation.disabled = !version.installed
    dom.detailIsolation.title = version.installed
      ? (version.isolated ? '当前实际隔离：mods 与存档在 versions\\<版本名>\\' : '当前实际共用：mods 与存档在 .minecraft 根目录')
      : '装好后才能设置'
  }

  // 下载按钮常驻。已安装的版本再点一次是「以它为模板新建一个同配置实例」，
  // 而不是变成校验修补——想修补请到「已安装」视图里操作。
  if (dom.downloadVersion) {
    if (state.installingLoader) {
      dom.downloadVersion.disabled = true
      dom.downloadVersion.textContent = '正在安装…'
    } else {
      dom.downloadVersion.disabled = false
      // 选中的加载器决定这个按钮做什么：原版 → 下载版本；加载器 → 装成独立实例。
      const loader = state.pendingLoader || 'vanilla'
      dom.downloadVersion.textContent =
        loader === 'vanilla'
          ? '下载此版本'
          : `下载并安装 ${LOADER_NAMES[loader] || loader}${state.pendingLoaderVersion[loader] ? ` ${state.pendingLoaderVersion[loader]}` : ''}`
    }
  }
}

async function loadPendingLoaders() {
  const mc = state.pendingVersion
  if (!mc) return
  const version = state.versions.find((item) => item.id === mc)
  const local = version?.local ? version : null
  if (local) {
    state.pendingLoader = local.loader || 'vanilla'
    renderLocalLoader(local)
    updateVersionDetail()
    return
  }
  // Versions no loader supports still get a local "vanilla only" answer, so no metadata request is
  // sent for ancient snapshots such as rd-132211.
  const support = loaderSupportFor(mc, version)
  dom.loaderHint.textContent = '安装加载器会生成一个独立的版本（与 PCL / HMCL 一致），原版直接使用该版本本身'
  const requestId = ++state.loaderRequestSeq

  if (!support.fabric && !support.quilt && !support.forge && !support.neoforge) {
    state.pendingLoader = 'vanilla'
    renderLoaderOptions({ vanilla: vanillaOption(mc) }, '该版本没有可用的模组加载器接口，仅支持原版启动。')
    updateVersionDetail()
    return
  }

  if (state.loaderCache.has(mc)) {
    const options = state.loaderCache.get(mc)
    if (state.pendingLoader !== 'vanilla' && !options[state.pendingLoader]) state.pendingLoader = 'vanilla'
    renderLoaderOptions(options)
    updateVersionDetail()
    return
  }

  renderLoaderSkeletons()
  try {
    const options = await getLoaderOptions(mc, support)
    if (requestId !== state.loaderRequestSeq || state.pendingVersion !== mc) return
    if (state.pendingLoader !== 'vanilla' && !options[state.pendingLoader]) state.pendingLoader = 'vanilla'
    renderLoaderOptions(options)
    updateVersionDetail()
  } catch (error) {
    if (requestId !== state.loaderRequestSeq || state.pendingVersion !== mc) return
    state.pendingLoader = 'vanilla'
    renderLoaderOptions({ vanilla: vanillaOption(mc) }, error.message)
    updateVersionDetail()
  }
}

/**
 * Which loaders can possibly exist for a version. Fabric/Quilt start at 1.14, NeoForge at 1.20.1,
 * and nothing supports versions older than 1.0. Skipping these requests is what keeps clicking
 * through ancient versions from flooding the metaservices.
 */
function loaderSupportFor(id, version) {
  const base = version?.baseVersion || id
  const release = parseReleaseNumber(base)
  const isOldType = version?.type === 'old_alpha' || version?.type === 'old_beta'
  const modern = release ? compareRelease(release, { major: 1, minor: 14, patch: 0 }) >= 0 : false
  return {
    fabric: modern && !isOldType,
    quilt: modern && !isOldType,
    forge: Boolean(release) && !isOldType && compareRelease(release, { major: 1, minor: 0, patch: 0 }) >= 0,
    neoforge: Boolean(release) && compareRelease(release, { major: 1, minor: 20, patch: 1 }) >= 0
  }
}

function parseReleaseNumber(text) {
  const match = String(text || '').match(/^(\d+)(?:\.(\d+))?(?:\.(\d+))?$/)
  if (!match) return null
  return { major: Number(match[1]), minor: Number(match[2] || 0), patch: Number(match[3] || 0) }
}

function compareRelease(a, b) {
  if (a.major !== b.major) return a.major - b.major
  if (a.minor !== b.minor) return a.minor - b.minor
  return a.patch - b.patch
}

// The loader metadata lookup is advisory only: give up after two seconds instead of waiting for
// every mirror retry, and cache the fallback so re-selecting the version is instant.
// 加载器元数据查询：现在后端会真的去查 Fabric/Forge 的版本列表，
// 2 秒在慢网下必然超时（表现为"加载器信息获取失败"）。给到 8 秒，
// 仍远小于用户会觉得卡住的阈值，超时后照旧退回纯原版。
const LOADER_LOOKUP_TIMEOUT = 8000

function getLoaderOptions(mcVersion, support) {
  if (state.loaderCache.has(mcVersion)) return Promise.resolve(state.loaderCache.get(mcVersion))
  if (state.loaderRequests.has(mcVersion)) return state.loaderRequests.get(mcVersion)

  const lookup = invoke(
    api.getLoaders(mcVersion, String(state.versions.find((item) => item.id === mcVersion)?.type || ''))
  )
  const task = withLoaderTimeout(lookup, LOADER_LOOKUP_TIMEOUT)
    .then((options) => {
      state.loaderCache.set(mcVersion, options)
      return options
    })
    .finally(() => {
      state.loaderRequests.delete(mcVersion)
    })

  state.loaderRequests.set(mcVersion, task)
  return task
}

function withLoaderTimeout(promise, timeout) {
  let timer
  const timeoutPromise = new Promise((_resolve, reject) => {
    timer = setTimeout(() => {
      const error = new Error('加载器元数据查询超时，已按原版处理')
      error.code = 'LOADER_TIMEOUT'
      reject(error)
    }, timeout)
  })
  return Promise.race([promise, timeoutPromise]).finally(() => clearTimeout(timer))
}

function vanillaOption(mcVersion) {
  return {
    type: 'vanilla',
    label: '原版',
    version: mcVersion,
    detail: '纯净的 Minecraft 体验',
    available: true
  }
}

/**
 * Install a loader as an independent version instance (PCL/HMCL model). After it succeeds the new
 * instance appears in the version list and becomes the pending selection.
 */
async function installLoaderInstance(mc, loader, loaderVersion) {
  if (state.installingLoader) return

  // 装之前先让用户给实例起个名字。
  // 同一个游戏版本装两次同一加载器（比如两个 Fabric 版本做对照）时，
  // 默认目录名会撞车，靠自定义名区分。名字取自右侧「显示名称」输入框，
  // 没改就留空，交给后端生成标准实例名。
  const defaultName = `${mc}-${loader}-${loaderVersion || ''}`.replace(/-+$/, '')
  const edited = dom.detailDisplayName && dom.detailDisplayName.dataset.dirty === '1'
  const trimmed = edited ? dom.detailDisplayName.value.trim() : ''
  const finalName = trimmed && trimmed !== defaultName ? trimmed : ''

  state.installingLoader = true
  state.installingLoaderType = loader
  // 后端任务 id 是 loader:<游戏版本>，把安装过程挂到左侧任务行，能看到库和资源的下载进度
  const loaderTaskId = `loader:${mc}`
  setDownloadTask(loaderTaskId, {
    kind: 'version',
    name: `${mc}-${loader}-${loaderVersion || ''}`.replace(/-+$/, ''),
    detail: '准备安装加载器…',
    percent: 0,
    status: 'downloading'
  })
  // 立刻把卡片切成「安装中…」并锁住下载按钮：安装要下载安装包，几秒内没有反馈
  // 会被当成"点了没反应"。
  loadPendingLoaders()
  if (dom.downloadVersion) {
    dom.downloadVersion.disabled = true
    dom.downloadVersion.textContent = '正在安装…'
  }
  try {
    const result = await invoke(
      api.installLoader({
        gameVersion: mc,
        loader,
        loaderVersion: loaderVersion || '',
        customName: finalName
      })
    )
    if (result.alreadyInstalled) {
      toast(`独立版本 ${result.id} 已安装`, 'info')
    } else {
      toast(`已安装独立版本 ${result.id}${result.librariesDownloaded ? `（含 ${result.librariesDownloaded} 个加载器库）` : ''}`, 'success')
    }
    appendLog('INFO', `已安装独立版本 ${result.id}（${loader} ${result.loaderVersion}）`)
    finishDownloadTask(loaderTaskId, 'done')
    await loadVersions(true)
    // 留在原版版本上，让卡片继续显示（可以接着装另一个加载器），
    // 新实例已经在左侧列表里。以前会跳到新实例，而实例页只显示
    // "本地自定义版本"，加载器卡片消失，看起来就像选不了加载器。
    if (state.versions.some((item) => item.id === result.id)) {
      state.pendingVersion = mc
      selectVersion(mc, { scroll: false })
      // selectVersion 会把选择重置成原版，这里把刚装的加载器选回来。
      state.pendingLoader = loader
      renderLoaderOptions(state.loaderCache.get(mc) || {}, '')
      updateVersionDetail()
    }
  } catch (error) {
    appendLog('ERROR', `加载器安装失败：${error.message}`)
    toast(error.message, 'error')
    finishDownloadTask(loaderTaskId, error.message === '下载已取消' ? 'cancelled' : 'error')
  } finally {
    state.installingLoader = false
    state.installingLoaderType = ''
    loadPendingLoaders()
    updateVersionDetail()
    resetSideStateIfIdle()
  }
}

function renderLoaderSkeletons() {
  const fragment = document.createDocumentFragment()
  for (let i = 0; i < 2; i++) {
    const skeleton = document.createElement('div')
    skeleton.className = 'loader-skeleton'
    fragment.append(skeleton)
  }
  dom.loaderOptions.replaceChildren(fragment)
}

/** 本机已装好的「原版版本 + 加载器」实例：1.21.1 + fabric → 1.21.1-fabric-0.16.9。 */
function installedLoaderInstance(mc, loader) {
  if (!mc || !loader || loader === 'vanilla') return ''
  const prefix = `${mc}-${loader}-`
  const hit = state.versions.find(
    (item) => (item.installed || item.local) && String(item.id).startsWith(prefix)
  )
  return hit ? hit.id : ''
}

function renderLoaderOptions(options, errorMessage = '') {
  const mc = state.pendingVersion
  const fragment = document.createDocumentFragment()
  const merged = options?.vanilla ? options : { ...options, vanilla: vanillaOption(mc) }

  for (const type of LOADER_ORDER) {
    const option = merged[type]
    if (!option) continue

    const button = document.createElement('button')
    button.type = 'button'
    button.className = 'loader-option'
    button.dataset.loader = type
    // 四张卡片都只是"选择"：选中后由下方下载按钮真正开始安装。
    if (state.pendingLoader === type) button.classList.add('selected')
    // 安装期间所有卡片都不可点，避免重复触发（重复点击以前会被静默忽略）。
    if (state.installingLoader) button.disabled = true

    const mark = document.createElement('span')
    mark.className = `loader-option-mark loader-mark-${type}`
    // 每个加载器用自己的图形标识（内联 SVG，不额外发请求）
    mark.innerHTML = LOADER_LOGOS[type] || LOADER_LOGOS.vanilla

    const copy = document.createElement('span')
    copy.className = 'loader-option-copy'
    const name = document.createElement('strong')
    name.textContent = option.label || LOADER_NAMES[type] || type
    const detail = document.createElement('small')
    detail.textContent = option.detail || (type === 'vanilla' ? '纯净原版' : option.version)
    copy.append(name, detail)

    if (type !== 'vanilla') {
      const action = document.createElement('em')
      action.className = 'loader-install-action'
      const installedId = installedLoaderInstance(mc, type)
      if (state.installingLoader) {
        action.textContent = state.installingLoaderType === type ? '安装中…' : '等待中'
      } else if (state.pendingLoader === type) {
        action.textContent = installedId ? `已选中 · 已安装 ${installedId}` : '已选中 · 点下方按钮安装'
      } else if (installedId) {
        action.textContent = `已安装 ${installedId}`
      } else {
        action.textContent = option.available === false ? '暂不可用' : '点击选择'
      }
      copy.append(action)
    }

    // Loader builds other than the newest stable stay reachable through a history panel.
    const history = Array.isArray(option.versions) ? option.versions : []
    if (type !== 'vanilla' && history.length > 1) {
      const chosen = state.pendingLoaderVersion[type] || ''
      if (chosen) {
        detail.textContent = `${option.label} ${chosen}（历史版本）`
      }
      const expand = document.createElement('button')
      expand.type = 'button'
      expand.className = 'loader-history-toggle'
      expand.textContent = state.loaderHistoryOpen.has(type) ? '收起历史版本' : '查看历史版本'
      expand.addEventListener('click', (event) => {
        event.stopPropagation()
        if (state.loaderHistoryOpen.has(type)) state.loaderHistoryOpen.delete(type)
        else state.loaderHistoryOpen.add(type)
        renderLoaderOptions(merged, errorMessage)
      })
      copy.append(expand)

      if (state.loaderHistoryOpen.has(type)) {
        const list = document.createElement('div')
        list.className = 'loader-history-list'
        for (const entry of history.slice(0, 60)) {
          const item = document.createElement('button')
          item.type = 'button'
          item.className = 'loader-history-item'
          if (chosen === entry.version) item.classList.add('selected')
          item.textContent = entry.version
          if (entry.stable) item.title = '稳定版'
          item.addEventListener('click', (event) => {
            event.stopPropagation()
            state.pendingLoaderVersion[type] = entry.version
            renderLoaderOptions(merged, errorMessage)
            updateVersionDetail()
          })
          list.append(item)
        }
        if (chosen) {
          const reset = document.createElement('button')
          reset.type = 'button'
          reset.className = 'loader-history-item is-reset'
          reset.textContent = '恢复最新稳定版'
          reset.addEventListener('click', (event) => {
            event.stopPropagation()
            delete state.pendingLoaderVersion[type]
            renderLoaderOptions(merged, errorMessage)
            updateVersionDetail()
          })
          list.append(reset)
        }
        copy.append(list)
      }
    }

    button.append(mark, copy)
    button.addEventListener('click', () => {
      // 只切换选中项，不在这里安装——用户先选好加载器，再按下方按钮。
      state.pendingLoader = type
      renderLoaderOptions(merged, errorMessage)
      updateVersionDetail()
    })
    fragment.append(button)
  }

  if (errorMessage) {
    const note = document.createElement('p')
    note.className = 'loader-error'
    note.textContent = '加载器信息获取失败，仍可使用原版启动。'
    note.title = errorMessage
    fragment.append(note)
  }

  dom.loaderOptions.replaceChildren(fragment)
}

function formatDate(value) {
  if (!value) return '日期未知'
  const date = new Date(value)
  if (Number.isNaN(date.getTime())) return '日期未知'
  return dateFormatter.format(date)
}

/* -------------------------------------------------------------------------- */
/* Mods                                                                       */
/* -------------------------------------------------------------------------- */

const MOD_LOADERS = new Set(['fabric', 'quilt', 'forge', 'neoforge'])

/** 按「游戏版本 + 加载器」找本机实例：1.21.11 + fabric → 1.21.11-fabric-0.16.9。 */
function findContentInstance(version, loader) {
  if (!version) return null
  const withLoader = Boolean(loader) && loader !== 'vanilla'
  const wanted = withLoader ? `${version}-${loader}` : version
  const pool = state.versions.filter((item) => item.installed || item.local)
  const exact = pool.find((item) => item.id === wanted)
  if (exact) return exact
  // 原版只认精确 id，否则 1.21.11-fabric-x 会被当成原版实例
  if (!withLoader) return null
  return pool.find((item) => String(item.id).startsWith(`${wanted}-`)) || null
}

function getModTarget() {
  const activeId = getActiveVersion()
  // 本地实例（含加载器派生版本）的"游戏版本"取 id 前缀：
  // 1.21.1-fabric-0.20.1 → 1.21.1；原版实例 id 就是游戏版本本身。
  // 之前依赖 baseVersion 字段，但本地扫描出来的条目不一定带这个字段，
  // 会导致这里取到空串、整页判定"没有模组加载器"。
  const baseOf = (id) => {
    if (!id) return ''
    const m = /^(.+?)-(fabric|forge|neoforge)-(.+)$/.exec(id)
    return m ? m[1] : id
  }
  const activeBase = baseOf(activeId)

  // 用户可以在下载页手动指定筛选版本与加载器，不再强制跟随主界面当前版本。
  const version = state.mods.gameVersion || activeBase
  // 没手动选加载器时，先看当前实例自己是什么加载器（1.7.10-forge-xxx → forge），
  // 不能用 settings.loader 兜底：那里几乎总是 vanilla，会把 Forge 模组装进
  // 原版实例的 mods 目录，看起来就像"隔离目录失效"。
  const loaderOfId = (id) => {
    const lower = String(id || '').toLowerCase()
    if (lower.includes('-neoforge')) return 'neoforge'
    if (lower.includes('-fabric')) return 'fabric'
    if (lower.includes('-quilt')) return 'quilt'
    if (lower.includes('-forge')) return 'forge'
    if (lower.includes('-optifine')) return 'optifine'
    return 'vanilla'
  }
  const loader =
    state.mods.loader || loaderOfId(activeId) || state.settings?.loader || 'vanilla'
  // 「自动」安装目标：用上面选的游戏版本 + 加载器去找对应实例（1.21.11 + fabric →
  // 1.21.11-fabric-x），把文件装进它自己的 mods。
  // 目录位置以后端判定为准（全局策略 + 单版本覆盖），这里只做展示与默认选中：
  // 只有该实例真的隔离时才默认选中它，否则退回公共目录。
  const matched = findContentInstance(version, loader)
  const isolationOn = state.settings?.isolationMode !== 'off' && Boolean(matched?.isolated)
  const autoTarget = isolationOn ? (matched?.id || activeId) : ''
  const projectType = state.mods.projectType || 'mod'
  const source = projectType === 'modpack' ? 'modrinth' : (state.mods.source || 'modrinth')
  return {
    version,
    loader,
    source,
    // 整合包自带游戏版本和加载器，不受当前实例限制
    supported: projectType === 'modpack' ? true : Boolean(version),
    key: `${source}|${version || ''}|${loader}`,
    isolationOn,
    activeId,
    matchedInstance: matched ? matched.id : '',
    targetVersionId: state.mods.installTarget || autoTarget,
    projectType: state.mods.projectType || 'mod',
    saveDir: state.modSaveDir || ''
  }
}

async function loadModsPage() {
  if (!state.settings) return
  // 版本清单可能还没拉完（刚启动就切到内容页），这里主动补一次，
  // 否则下拉框会是空的、整页误判成"没有模组加载器"。
  if (!state.versions.length) {
    try {
      await loadVersions(false)
    } catch {
      /* 拉不到就按空处理，下面会显示对应提示 */
    }
  }
  populateContentTargets()
  const target = getModTarget()
  updateModsTargetUI(target)
  await loadInstalledMods(true)

  if (!target.supported) {
    state.mods.loadedKey = ''
    state.mods.results = []
    state.mods.error = ''
    renderModsNoLoader(target)
    return
  }

  if (state.mods.loadedKey !== target.key && !state.mods.loading) {
    dom.modSearchInput.value = ''
    state.mods.results = []
    state.mods.query = ''
    await searchMods('')
  }
}

function updateModsTargetUI(target) {
  const loaderLabel = loaderDisplay(target.loader)
  const isModpack = (target.projectType || 'mod') === 'modpack'
  dom.modsGameVersion.textContent = isModpack ? '由整合包决定' : target.version || '—'
  dom.modsLoaderName.textContent = isModpack ? '由整合包决定' : loaderLabel
  dom.modsTargetLabel.textContent = isModpack
    ? '整合包 → 独立实例'
    : target.version
      ? `${target.version} · ${loaderLabel}`
      : '未选择版本'

  // 真实落盘目录：实例目标 → versions/<id>/<mods|resourcepacks|shaderpacks>，
  // 否则 → 公共 gameDir/<...>；整合包则落在 versions/ 下新建的实例里
  const folder = contentFolderName(target.projectType)
  const saveDir = isModpack
    ? state.appInfo?.versionsDir || ''
    : resolveContentFolder()
  dom.modsFolderPath.textContent = saveDir || '—'
  dom.modsFolderPath.title = saveDir || ''

  if (dom.modsDirHint) {
    dom.modsDirHint.textContent = isModpack
      ? '整合包会解成一个独立实例，自带游戏版本、加载器和模组，导入后直接切换过去启动。'
      : modTargetHint(target, folder, loaderLabel)
  }
  dom.modSearchInput.disabled = !target.supported
  dom.modSearchBtn.disabled = !target.supported
  if (dom.modSourceToggle) {
    dom.modSourceToggle.textContent = '来源：' + (target.source === 'curseforge' ? 'CurseForge' : 'Modrinth')
    dom.modSourceToggle.disabled = isModpack
  }
  if (dom.modSearchInput) {
    dom.modSearchInput.placeholder = target.source === 'curseforge'
      ? '在 CurseForge 搜索模组/资源包/光影包…'
      : '搜索 Modrinth 模组…'
  }

  dom.modsCompat.className = `compat-banner${target.supported ? ' ok' : ' warn'}`
  if (isModpack) {
    dom.modsCompatTitle.textContent = '整合包整包安装'
    dom.modsCompatText.textContent =
      '整合包自带游戏版本和加载器，装完会多出一个独立实例；下方列表显示已装过的整合包。'
  } else if (target.supported) {
    dom.modsCompatTitle.textContent = '兼容性目标已锁定'
    dom.modsCompatText.textContent = `只显示支持 Minecraft ${target.version} 与 ${loaderLabel} 的模组。`
  } else if (!target.version) {
    dom.modsCompatTitle.textContent = '尚未选择 Minecraft 版本'
    dom.modsCompatText.textContent = '请先在版本库中选择游戏版本与模组加载器。'
  } else {
    dom.modsCompatTitle.textContent = '当前实例没有模组加载器'
    dom.modsCompatText.textContent = `原版 Minecraft ${target.version} 无法加载模组，请先在版本库选择 Fabric、Forge 或 NeoForge。`
  }
}

/** 内容类型对应的子目录名。 */
function contentFolderName(projectType) {
  if (projectType === 'resourcepack') return 'resourcepacks'
  if (projectType === 'shader') return 'shaderpacks'
  return 'mods'
}

/** 当前内容目标真正落盘的目录：实例 → versions/<id>/<子目录>，否则 → 公共 <子目录>。 */
function resolveContentFolder() {
  const info = state.appInfo || {}
  const target = getModTarget()
  if (state.modSaveDir) return state.modSaveDir
  const folder = contentFolderName(target.projectType)
  if (target.targetVersionId) {
    return `${info.versionsDir || ''}\\${target.targetVersionId}\\${folder}`
  }
  return `${info.gameDir || ''}\\${folder}`
}

/** 说明文件到底会落到哪个目录，以及为什么。 */
function modTargetHint(target, folder, loaderLabel) {
  if (!target.supported) return '请先选择要安装到的游戏版本。'
  if (state.modSaveDir) {
    return '下载的内容会保存到上面选择的文件夹；下载时仍可再次更改。'
  }
  if (state.mods.installTarget) {
    return `已手动指定实例：文件会装进 ${state.mods.installTarget} 自己的 ${folder} 目录。`
  }
  if (target.isolationOn) {
    if (target.matchedInstance) {
      return `已按 ${target.version} + ${loaderLabel} 匹配到实例 ${target.matchedInstance}，文件会装进它的 ${folder} 目录。`
    }
    return `本机还没有 ${target.version} 对应的 ${loaderLabel} 实例，暂时装进当前使用版本 ${target.activeId || '—'}；建议先去版本库为该版本安装加载器。`
  }
  return `版本隔离未开启，所有版本共用上面这个 ${folder} 文件夹。想让每个版本用各自的 ${folder}，请到 设置 → 启动 开启「版本隔离」。`
}

function renderModsNoLoader(target) {
  const title = target.version ? '需要模组加载器' : '尚未选择版本'
  const detail = target.version
    ? `原版 Minecraft ${target.version} 不能加载模组。请前往版本库，为该版本选择 Fabric、Forge 或 NeoForge。`
    : '请先在版本库中选定游戏版本和加载器，再回到模组工坊。'
  dom.modsResultMeta.textContent = '未启用模组加载器'
  if (dom.modPagination) {
    dom.modPagination.hidden = true
    dom.modPagination.replaceChildren()
  }
  const empty = createModsEmpty(title, detail)
  const action = document.createElement('button')
  action.type = 'button'
  action.className = 'ghost-btn small'
  action.textContent = '前往版本库'
  action.addEventListener('click', () => navigate('versions'))
  empty.append(action)
  dom.modResults.replaceChildren(empty)
}

function createModsEmpty(title, detail) {
  const wrap = document.createElement('div')
  wrap.className = 'mods-empty'
  const strong = document.createElement('strong')
  strong.textContent = title
  const span = document.createElement('span')
  span.textContent = detail
  wrap.append(strong, span)
  return wrap
}

async function searchMods(query, page = 1) {
  const target = getModTarget()
  if (!target.supported) {
    renderModsNoLoader(target)
    return
  }

  const requestSeq = ++state.mods.requestSeq
  const normalizedQuery = String(query || '').trim()
  const pageSize = 20
  const safePage = Math.max(1, Number(page) || 1)
  state.mods.loading = true
  state.mods.error = ''
  dom.modSearchBtn.disabled = true
  dom.modsResultMeta.textContent = target.source === 'curseforge' ? '正在连接 CURSEFORGE / API…' : '正在连接 MODRINTH / API V2…'
  renderModSkeletons()

  try {
    const data = await invoke(
      api.searchMods({
        query: normalizedQuery,
        source: target.source,
        gameVersion: target.version,
        loader: target.loader,
        projectType: target.projectType || 'mod',
        limit: pageSize,
        offset: (safePage - 1) * pageSize
      })
    )
    if (requestSeq !== state.mods.requestSeq || getModTarget().key !== target.key) return
    state.mods.results = data.hits || []
    state.mods.total = Number(data.total) || 0
    state.mods.query = data.query || normalizedQuery
    state.mods.loadedKey = target.key
    state.mods.page = 1
    state.mods.error = ''
    renderModResults(target)
  } catch (error) {
    if (requestSeq !== state.mods.requestSeq || getModTarget().key !== target.key) return
    state.mods.error = error.message
    state.mods.results = []
    dom.modsResultMeta.textContent = 'MODRINTH 请求失败'
    if (dom.modPagination) {
      dom.modPagination.hidden = true
      dom.modPagination.replaceChildren()
    }
    const empty = createModsEmpty('无法获取模组列表', error.message)
    const retry = document.createElement('button')
    retry.type = 'button'
    retry.className = 'ghost-btn small'
    retry.textContent = '重试'
    retry.addEventListener('click', () => searchMods(normalizedQuery))
    empty.append(retry)
    dom.modResults.replaceChildren(empty)
    toast(`${target.source === 'curseforge' ? 'CurseForge' : 'Modrinth'} 搜索失败：${error.message}`, 'error')
  } finally {
    if (requestSeq === state.mods.requestSeq) {
      state.mods.loading = false
      dom.modSearchBtn.disabled = !target.supported
    }
  }
}

function renderModSkeletons() {
  if (dom.modPagination) {
    dom.modPagination.hidden = true
    dom.modPagination.replaceChildren()
  }
  const fragment = document.createDocumentFragment()
  for (let i = 0; i < 4; i++) {
    const skeleton = document.createElement('div')
    skeleton.className = 'mod-skeleton'
    skeleton.innerHTML =
      '<span class="skeleton-mark"></span><span class="skeleton-lines"><i></i><i></i><i></i></span>'
    fragment.append(skeleton)
  }
  dom.modResults.replaceChildren(fragment)
}

const MODS_PER_PAGE = 20

function renderModResults(target) {
  const hits = state.mods.results
  if (!hits.length) {
    dom.modsResultMeta.textContent = '0 个兼容项目'
    dom.modPagination.hidden = true
    dom.modPagination.replaceChildren()
    dom.modResults.replaceChildren(
      createModsEmpty(
        '没有找到兼容模组',
        `Modrinth 上没有返回适配 Minecraft ${target.version} · ${loaderDisplay(target.loader)} 的结果。`
      )
    )
    return
  }

  // 后端分页：每次只请求一页，所以这里不再前端切片
  const totalPages = Math.max(1, Math.ceil((state.mods.total || hits.length) / MODS_PER_PAGE))
  const page = Math.min(Math.max(1, state.mods.page || 1), totalPages)
  state.mods.page = page
  const slice = hits
  const start = (page - 1) * MODS_PER_PAGE
  const end = start + hits.length

  dom.modsResultMeta.textContent = `第 ${start + 1}–${end} 个 / 共 ${state.mods.total} 个兼容项目`
  const fragment = document.createDocumentFragment()
  for (const mod of slice) {
    const card = document.createElement('article')
    card.className = 'mod-card'

    const mark = document.createElement('span')
    mark.className = 'mod-mark'
    mark.textContent = modInitials(mod.titleZh || mod.title)
    applyModIcon(mark, mod)

    const main = document.createElement('div')
    main.className = 'mod-card-main'

    const titleRow = document.createElement('div')
    titleRow.className = 'mod-title-row'
    const title = document.createElement('h3')
    // Show the community Chinese title first, with the original English name underneath.
    title.textContent = mod.titleZh || mod.title
    if (mod.titleZh && mod.titleZh !== mod.title) title.title = mod.title
    const source = document.createElement('span')
    source.className = 'mod-source-tag'
    source.textContent = target.source === 'curseforge' ? 'CURSEFORGE' : 'MODRINTH'
    titleRow.append(title, source)

    if (mod.titleZh && mod.titleZh !== mod.title) {
      const original = document.createElement('small')
      original.className = 'mod-original-title'
      original.textContent = mod.title
      titleRow.append(original)
    }

    const desc = document.createElement('p')
    desc.className = 'mod-desc'
    desc.textContent = mod.description || '这个项目没有公开描述。'

    const meta = document.createElement('div')
    meta.className = 'mod-meta'
    const downloads = document.createElement('span')
    downloads.className = 'mod-stat'
    downloads.textContent = `↓ ${formatCompactNumber(mod.downloads)}`
    meta.append(downloads)
    for (const category of (mod.categories || []).slice(0, 3)) {
      const tag = document.createElement('span')
      tag.className = 'mod-category'
      tag.textContent = category
      meta.append(tag)
    }

    main.append(titleRow, desc, meta)

    const installed = isProjectInstalled(mod)
    const installing = state.mods.installing.has(mod.projectId)
    const actions = document.createElement('div')
    actions.className = 'mod-actions'

    const install = document.createElement('button')
    install.type = 'button'
    install.className = 'mod-install-btn'
    install.dataset.projectId = mod.projectId
    install.textContent = installed ? '已安装' : installing ? '下载中…' : '安装'
    install.disabled = installed || installing
    if (!installed) install.addEventListener('click', () => installMod(mod, install, target))

    // Any build of the project (not only the newest stable one) can be picked from a list.
    const allVersions = document.createElement('button')
    allVersions.type = 'button'
    allVersions.className = 'mod-version-btn'
    allVersions.textContent = '选择版本'
    allVersions.addEventListener('click', () => openModVersionsDialog(mod, target))

    actions.append(install, allVersions)
    card.append(mark, main, actions)
    fragment.append(card)
  }
  dom.modResults.replaceChildren(fragment)
  renderModPagination(totalPages, page)
}

/** Page-number buttons like "1 2 3 4 >" with the current page underlined. Always visible when a
 * mod list is shown; a single page renders as "‹ 1 ›" with both arrows disabled. */
function renderModPagination(totalPages, current) {
  const nav = dom.modPagination
  if (!nav) return
  const fragment = document.createDocumentFragment()
  const makeButton = (label, page, disabled) => {
    const button = document.createElement('button')
    button.type = 'button'
    button.className = 'mod-page-btn'
    if (page === current) button.classList.add('active')
    if (disabled) {
      button.disabled = true
      button.classList.add('disabled')
    }
    button.textContent = label
    if (!disabled && page !== current) {
      button.addEventListener('click', () => {
        state.mods.page = page
        // 后端分页：翻页要重新请求对应 offset
        searchMods(state.mods.query, page).catch(() => {})
      })
    }
    return button
  }
  fragment.append(makeButton('‹', current - 1, current <= 1))
  for (const item of modPageWindow(current, totalPages)) {
    if (item === '…') {
      const ellipsis = document.createElement('span')
      ellipsis.className = 'mod-page-ellipsis'
      ellipsis.textContent = '…'
      fragment.append(ellipsis)
    } else {
      fragment.append(makeButton(String(item), item, false))
    }
  }
  fragment.append(makeButton('>', current + 1, current >= totalPages))
  nav.replaceChildren(fragment)
  // 之前这个容器始终是 hidden，分页按钮根本没显示过
  nav.hidden = totalPages <= 1
}

function modPageWindow(current, total) {
  const wanted = new Set([1, 2, total - 1, total, current - 1, current, current + 1])
  const pages = [...wanted].filter((page) => page >= 1 && page <= total).sort((a, b) => a - b)
  const out = []
  let last = 0
  for (const page of pages) {
    if (page - last > 1) out.push('…')
    out.push(page)
    last = page
  }
  return out
}

function modInitials(title) {
  const compact = String(title || 'MOD').replace(/[^a-zA-Z0-9\u4e00-\u9fa5]/g, '')
  return (compact.slice(0, 2) || 'M').toUpperCase()
}

function isProjectInstalled(mod) {
  if (
    state.mods.installed.some(
      (file) => file.projectId && file.projectId === mod.projectId
    )
  ) {
    return true
  }
  const slug = String(mod.slug || '').toLowerCase().replace(/[^a-z0-9]/g, '')
  if (slug.length < 3) return false
  return state.mods.installed.some((file) =>
    String(file.name).toLowerCase().replace(/[^a-z0-9]/g, '').includes(slug)
  )
}

/** Modal listing every compatible build of a mod so an older version can be installed. */
async function openModVersionsDialog(mod, target) {
  const existing = document.getElementById('modVersionsModal')
  if (existing) existing.remove()

  const modal = document.createElement('div')
  modal.id = 'modVersionsModal'
  modal.className = 'modal-backdrop'
  const panel = document.createElement('div')
  panel.className = 'modal-panel mod-versions-panel'

  const head = document.createElement('div')
  head.className = 'modal-head'
  const title = document.createElement('h3')
  title.textContent = `${mod.title} · 选择版本`
  const close = document.createElement('button')
  close.type = 'button'
  close.className = 'icon-btn'
  close.textContent = '×'
  close.addEventListener('click', () => modal.remove())
  head.append(title, close)

  const body = document.createElement('div')
  body.className = 'mod-versions-body'
  body.textContent = '正在获取可用版本…'
  panel.append(head, body)
  modal.append(panel)
  modal.addEventListener('click', (event) => {
    if (event.target === modal) modal.remove()
  })
  document.body.append(modal)

  try {
    const data = await invoke(
      api.getModVersions({ projectId: mod.projectId, source: target.source, gameVersion: target.version, loader: target.loader })
    )
    const versions = data?.versions || []
    if (!versions.length) {
      body.textContent = '没有与当前版本和加载器兼容的模组文件。'
      return
    }
    const list = document.createElement('div')
    list.className = 'mod-version-list'
    for (const version of versions) {
      const row = document.createElement('button')
      row.type = 'button'
      row.className = 'mod-version-row'
      const label = document.createElement('strong')
      label.textContent = version.name || version.versionNumber
      const meta = document.createElement('small')
      meta.textContent = [
        version.type === 'release' ? '正式版' : version.type === 'beta' ? '测试版' : 'Alpha',
        version.gameVersions.slice(0, 3).join(' / '),
        version.datePublished ? formatDate(version.datePublished) : '',
        version.size ? `${Math.round(version.size / 1024)} KB` : ''
      ]
        .filter(Boolean)
        .join(' · ')
      row.append(label, meta)
      row.addEventListener('click', () => {
        modal.remove()
        const installButton = document.querySelector(
          `.mod-install-btn[data-project-id="${CSS.escape(mod.projectId)}"]`
        )
        if (installButton) {
          installButton.disabled = false
          installButton.textContent = '安装'
          installMod(mod, installButton, target, version.id)
        }
      })
      list.append(row)
    }
    body.replaceChildren(list)
  } catch (error) {
    body.textContent = `获取版本失败：${error.message}`
  }
}

/**
 * Swap the initials placeholder for the real project icon. Icons are fetched by the main process
 * and returned as data URLs because the renderer CSP does not allow remote images.
 */
async function applyModIcon(mark, mod) {
  if (!mod?.projectId) return
  const key = mod.projectId
  if (state.mods.icons.has(key)) {
    const data = state.mods.icons.get(key)
    if (data) setModIcon(mark, data)
    return
  }
  try {
    const data = await invoke(api.getModIcon({ projectId: mod.projectId, iconUrl: mod.iconUrl || '' }))
    state.mods.icons.set(key, data || '')
    if (data && mark.isConnected) setModIcon(mark, data)
  } catch {
    state.mods.icons.set(key, '')
  }
}

function setModIcon(mark, dataUrl) {
  if (!/^data:image\//i.test(String(dataUrl))) return
  const image = document.createElement('img')
  image.className = 'mod-mark-icon'
  image.alt = ''
  image.loading = 'lazy'
  image.src = dataUrl
  mark.textContent = ''
  mark.append(image)
  mark.classList.add('has-icon')
}

async function installMod(mod, button, target, chosenVersionId = '') {
  if (state.mods.installing.has(mod.projectId)) return

  // 整合包后端用的任务 id 是 modpack:<projectId>，和普通模组不同，别串了
  const isModpackTarget = (target.projectType || 'mod') === 'modpack'
  const modTaskId = isModpackTarget ? `modpack:${mod.projectId}` : `mod:${mod.projectId}`
  // 以前每次都会弹目录选择框；现在目标实例由下拉框决定，
  // 只有用户显式点过"自定义目录"（state.modSaveDir 非空）时才沿用那个目录。
  state.mods.installing.add(mod.projectId)
  button.disabled = true
  button.textContent = '下载中…'
  setDownloadTask(modTaskId, {
    kind: 'mod',
    name: mod.title || mod.projectId,
    detail: '准备下载…',
    percent: 0,
    status: 'downloading'
  })

  try {
    // 整合包不是"往目录里丢一个文件"，而是解出一整个实例，走单独的接口
    const result =
      (target.projectType || 'mod') === 'modpack'
        ? await invoke(
            api.installModpack({
              projectId: mod.projectId,
              versionId: chosenVersionId,
              name: mod.title || ''
            })
          )
        : await invoke(
            api.installMod({
              projectId: mod.projectId,
              source: target.source || 'modrinth',
              projectType: target.projectType || 'mod',
              versionId: chosenVersionId,
              targetVersionId: target.targetVersionId || '',
              gameVersion: target.version,
              loader: target.loader,
              targetDir: state.modSaveDir || ''
            })
          )
    if ((target.projectType || 'mod') === 'modpack') {
      toast(`整合包已装成实例 ${result.id}（${result.files} 个文件）`, 'success')
      await loadVersions(true).catch(() => {})
      finishDownloadTask(modTaskId, 'done')
      resetSideStateIfIdle()
      button.textContent = '已安装'
      button.disabled = true
      return
    }
    toast(
      result.alreadyInstalled
        ? `${result.fileName} 已存在，无需重复下载。`
        : `已下载 ${result.fileName} → ${
            result.isolated ? `实例 ${result.targetVersionId} 的 mods` : 'mods 文件夹'
          }`,
      'success'
    )
    appendLog('INFO', `已安装模组 ${result.fileName}（${mod.title}）到 ${result.path || ''}。`)
    await loadInstalledMods(true)
    button.textContent = '已安装'
    button.disabled = true
    finishDownloadTask(modTaskId, 'done')
  } catch (error) {
    button.disabled = false
    button.textContent = '重试'
    toast(`模组安装失败：${error.message}`, 'error')
    finishDownloadTask(modTaskId, error.message === '下载已取消' ? 'cancelled' : 'error')
  } finally {
    state.mods.installing.delete(mod.projectId)
  }
}

async function loadInstalledMods(force = false) {
  if (state.mods.installedLoading) return
  if (state.mods.local && !force) {
    renderInstalledMods()
    return
  }
  state.mods.installedLoading = true
  if (!state.mods.local?.length) renderInstalledSkeleton()
  try {
    const target = getModTarget()
    // 整合包不是目录里的文件，而是独立实例，单独取
    if ((target.projectType || 'mod') === 'modpack') {
      const packs = await invoke(api.listModpacks())
      const list = Array.isArray(packs) ? packs : []
      state.mods.local = list.map((pack) => ({
        name: pack.name || pack.id,
        fileName: pack.id,
        instanceId: pack.id,
        size: 0,
        kind: 'modpack',
        meta: [pack.gameVersion, pack.loader].filter(Boolean).join(' · ')
      }))
      state.mods.installed = state.mods.local.map((item) => item.name)
      renderInstalledMods('')
      return
    }
    const data = await invoke(
      api.listLocalContent({
        projectType: target.projectType || 'mod',
        targetVersionId: target.targetVersionId || ''
      })
    )
    const items = Array.isArray(data?.items) ? data.items : []
    state.mods.local = items
    // 老代码按"文件名数组"判断某个项目是否已安装，这里保持同一个形状
    state.mods.installed = items.map((item) => item.name)
    renderInstalledMods(data?.dir || '')
    if (state.mods.results.length && state.page === 'mods') {
      renderModResults(getModTarget())
    }
  } catch (error) {
    dom.installedModsList.replaceChildren(
      createModsEmpty('无法读取内容目录', error.message)
    )
    dom.installedModsCount.textContent = '0'
  } finally {
    state.mods.installedLoading = false
  }
}

function renderInstalledSkeleton() {
  const fragment = document.createDocumentFragment()
  for (let i = 0; i < 2; i++) {
    const skeleton = document.createElement('div')
    skeleton.className = 'installed-skeleton'
    fragment.append(skeleton)
  }
  dom.installedModsList.replaceChildren(fragment)
}

const CONTENT_TYPE_LABEL = { mod: '模组', resourcepack: '资源包', shader: '光影包', modpack: '整合包' }

function renderInstalledMods(dir) {
  const items = state.mods.local || []
  const target = getModTarget()
  const projectType = target.projectType || 'mod'
  dom.installedModsCount.textContent = String(items.length)
  if (dom.installedModsTitle) {
    dom.installedModsTitle.textContent = `已安装${CONTENT_TYPE_LABEL[projectType] || '内容'}`
  }
  if (!items.length) {
    const where =
      projectType === 'modpack'
        ? '还没有装过整合包'
        : `${contentFolderName(projectType)} 文件夹为空`
    const empty = createModsEmpty(where, `下载的${CONTENT_TYPE_LABEL[projectType] || '内容'}会显示在这里。`)
    empty.classList.add('small')
    dom.installedModsList.replaceChildren(empty)
    return
  }

  const fragment = document.createDocumentFragment()
  for (const item of items) {
    const row = document.createElement('div')
    row.className = 'installed-item content-row'
    if (item.disabled) row.classList.add('is-disabled')

    const mark = document.createElement('span')
    mark.className = 'installed-mark'
    mark.innerHTML = '<svg><use href="#i-package"></use></svg>'

    const copy = document.createElement('div')
    copy.className = 'installed-copy'
    const name = document.createElement('strong')
    name.textContent = item.name
    name.title = item.fileName || item.name

    const meta = document.createElement('span')
    const bits = []
    if (item.kind === 'modpack') {
      if (item.meta) bits.push(item.meta)
      bits.push(`实例 ${item.instanceId}`)
    } else {
      bits.push(formatBytes(item.size))
      if (item.loader) bits.push(loaderDisplay(item.loader))
      if (item.scope === 'shared') bits.push('公共目录')
      if (item.disabled) bits.push('已禁用')
    }
    meta.textContent = bits.join(' · ')
    copy.append(name, meta)

    const actions = document.createElement('div')
    actions.className = 'content-actions'

    if (item.kind === 'modpack') {
      const open = document.createElement('button')
      open.type = 'button'
      open.className = 'ghost-btn tiny'
      open.textContent = '打开目录'
      open.addEventListener('click', () => {
        invoke(api.openVersionFolder(item.instanceId)).catch((error) =>
          toast(error.message, 'error')
        )
      })
      actions.append(open)
      row.append(mark, copy, actions)
      fragment.append(row)
      continue
    }

    // 光影的"启用"= 选中为当前光影，所以开关文案单独处理
    const toggle = document.createElement('button')
    toggle.type = 'button'
    toggle.className = 'ghost-btn tiny'
    toggle.textContent =
      projectType === 'shader' ? (item.selected ? '取消' : '使用') : item.enabled ? '禁用' : '启用'
    toggle.addEventListener('click', () => toggleContent(item, !item.enabled, toggle))

    const remove = document.createElement('button')
    remove.type = 'button'
    remove.className = 'ghost-btn tiny danger'
    remove.textContent = '删除'
    remove.addEventListener('click', () => removeContent(item, remove))

    actions.append(toggle, remove)
    row.append(mark, copy, actions)
    fragment.append(row)
  }
  dom.installedModsList.replaceChildren(fragment)
  if (dir && dom.modsFolderPath && !state.modSaveDir) {
    // 列表读的是真实落盘目录，跟侧栏"保存到"保持一致
    dom.modsFolderPath.textContent = dir
    dom.modsFolderPath.title = dir
  }
}

async function toggleContent(item, enabled, button) {
  const target = getModTarget()
  button.disabled = true
  try {
    await invoke(
      api.setContentEnabled({
        projectType: target.projectType || 'mod',
        targetVersionId: target.targetVersionId || '',
        name: item.name,
        enabled
      })
    )
    await loadInstalledMods(true)
  } catch (error) {
    button.disabled = false
    toast(`操作失败：${error.message}`, 'error')
  }
}

async function removeContent(item, button) {
  const label = CONTENT_TYPE_LABEL[getModTarget().projectType || 'mod'] || '内容'
  if (!window.confirm(`确定删除这个${label}吗？\n${item.name}\n\n文件会直接从磁盘删除，不能恢复。`)) {
    return
  }
  const target = getModTarget()
  button.disabled = true
  try {
    await invoke(
      api.removeContent({
        projectType: target.projectType || 'mod',
        targetVersionId: target.targetVersionId || '',
        names: [item.name]
      })
    )
    await loadInstalledMods(true)
  } catch (error) {
    button.disabled = false
    toast(`删除失败：${error.message}`, 'error')
  }
}

function formatCompactNumber(value) {
  const number = Number(value) || 0
  if (number >= 1_000_000_000) return `${(number / 1_000_000_000).toFixed(1)}B`
  if (number >= 1_000_000) return `${(number / 1_000_000).toFixed(1)}M`
  if (number >= 1_000) return `${(number / 1_000).toFixed(1)}K`
  return String(number)
}

/* -------------------------------------------------------------------------- */
/* Home                                                                        */
/* -------------------------------------------------------------------------- */

/**
 * 当前"使用中"的版本 id。
 *
 * 只认用户真正设置过的 settings.version，并且该版本必须在本机清单里。
 * 原来会在没有设置时退回到 state.latest.release（官方最新正式版），
 * 导致一台什么都没装的机器上也显示"当前版本 26.3"——那是官方清单的第一条，
 * 不是用户选中的东西。
 */
function getActiveVersion() {
  const id = state.settings?.version
  if (!id) return ''
  return state.versions.some((item) => item.id === id) ? id : ''
}

function loaderDisplay(type) {
  if (!type || type === 'vanilla') return '原版'
  return LOADER_NAMES[type] || type
}

function updateHomeVersion() {
  if (!state.settings) return
  const version = getActiveVersion()
  const versionInfo = state.versions.find((item) => item.id === version)
  const localLoader = versionInfo?.local
    ? versionInfo.loader && versionInfo.loader !== 'vanilla'
      ? `本地 · ${loaderDisplay(versionInfo.loader)}`
      : '本地版本'
    : ''
  dom.heroVersion.textContent = version || '—'
  dom.heroLoader.textContent = localLoader || loaderDisplay(state.settings.loader)
  dom.heroInstanceChip.textContent = versionInfo?.installed ? '已安装 · 可直接启动' : '新世界 · 等待首次安装'
  dom.heroInstanceChip.style.color = versionInfo?.installed ? 'var(--accent)' : 'var(--warm)'

  dom.homeMemory.textContent = memoryLabel(state.settings.maxMemory)
  dom.homeJavaMode.textContent = state.settings.javaMode === 'manual' ? '手动指定' : '自动下载'
  dom.runtimeMemoryValue.textContent = String(Math.round((state.settings.maxMemory / 1024) * 10) / 10)
  dom.runtimeMemoryText.textContent = `${state.settings.maxMemory} MB 上限`
  dom.runtimeJava.textContent = state.settings.javaMode === 'manual' ? '手动指定' : '自动管理'
  updateRuntimeStats()
  updateLaunchAvailability()

  const loaderText = localLoader || loaderDisplay(state.settings.loader)
  if (!state.account) {
    dom.launchButtonSub.textContent = '请先登录账户'
  } else if (!version) {
    dom.launchButtonSub.textContent = '请选择一个 Minecraft 版本'
  } else {
    dom.launchButtonSub.textContent = `${version} · ${loaderText}`
  }
}

function updateRuntimeStats() {
  const installed = state.versions.filter((version) => version.installed).length
  dom.runtimeInstalled.textContent = `${installed} 个版本`
}

async function refreshHomeLoader() {
  if (!state.settings) return
  const active = state.versions.find((item) => item.id === getActiveVersion())
  if (active?.local) {
    updateHomeVersion()
    return
  }
  if (state.settings.loader === 'vanilla') {
    updateHomeVersion()
    return
  }

  const version = getActiveVersion()
  if (!version) return

  try {
    const options = await getLoaderOptions(version)
    if (!options[state.settings.loader]) {
      // This can mean "not supported" or just "the metadata endpoint is unreachable right now".
      // Keep the saved choice instead of silently downgrading the player's instance. The launch
      // path performs a forced lookup and reports the precise problem if it is really unsupported.
      toast(
        `${loaderDisplay(state.settings.loader)} 的版本信息暂不可用，已保留当前选择；启动时会再次尝试。`,
        'error'
      )
    }
  } catch {
    // Keep the saved loader; the launcher will report a precise error at launch time.
  }
  updateHomeVersion()
}

function updateLaunchAvailability() {
  if (!state.settings) return
  const status = state.launch.status
  const cancelling = status === 'cancelling'
  // 只有"正在启动/正在取消"才锁按钮：游戏跑起来之后按钮还原成「开始游戏」，
  // 这样能直接再开一个（多个游戏可以同时运行）。
  const active = status === 'launching' || cancelling
  const canCancel =
    (status === 'launching' && state.launch.cancelReady) || status === 'cancelling'

  dom.launchButton.disabled = active
  dom.cancelLaunch.hidden = !canCancel
  dom.cancelLaunch.disabled = cancelling
  dom.cancelLaunch.textContent = cancelling ? '正在取消…' : '取消启动'
  dom.hudCancel.hidden = !canCancel
  dom.hudCancel.disabled = cancelling
  dom.hudCancel.textContent = cancelling ? '正在取消…' : '取消启动'

  const runningCount = (state.runningGames || []).length
  dom.launchStateLabel.textContent = cancelling
    ? '取消中'
    : status === 'launching'
      ? '启动中'
      : runningCount > 0
        ? `运行中 ${runningCount}`
        : '待命'
  dom.launchButtonLabel.textContent = cancelling
    ? '正在取消…'
    : status === 'launching'
      ? '正在启动…'
      : '开始游戏'

  let launchHint = ''
  if (status === 'launching') {
    launchHint = '正在准备游戏文件，可以点击下方按钮取消启动。'
  } else if (cancelling) {
    launchHint = '正在停止下载和启动流程，请稍候。'
  } else if (runningCount > 0) {
    const sameRunning = (state.runningGames || []).some((game) => game.id === state.settings.version)
    launchHint = sameRunning
      ? '当前实例已在运行，先在下面的列表里关掉它才能再启动；换一个版本可以同时开。'
      : `已有 ${runningCount} 个游戏在运行，可以再启动一个别的实例；下面的列表里能直接关掉它们。`
  }
  dom.launchHint.textContent = launchHint
  dom.launchHint.hidden = !launchHint
}

async function handleCancelLaunch() {
  if (state.launch.status === 'cancelling') return
  if (state.launch.status !== 'launching') {
    toast('当前没有正在启动的游戏。')
    return
  }

  state.launch.status = 'cancelling'
  updateLaunchAvailability()
  updateTitlebarStatus()
  try {
    await invoke(api.cancelLaunch())
  } catch (error) {
    state.launch.status = 'launching'
    updateLaunchAvailability()
    updateTitlebarStatus()
    toast(error.message, 'error')
  }
}

async function handleLaunch() {
  // 已经跑着的游戏不再挡住启动按钮：可以同时开多个
  if (state.launch.status === 'launching' || state.launch.status === 'cancelling') {
    return
  }
  if (!state.account) {
    toast('请先登录账户，再开始游戏。', 'error')
    openAccountModal()
    return
  }
  if (!state.settings.version) {
    toast('请先选择一个 Minecraft 版本。', 'error')
    navigate('versions')
    return
  }
  // 一个实例只允许开一个：两个进程共用一个版本目录会互相覆盖设置和存档
  const sameInstance = (state.runningGames || []).find(
    (game) => game.id === state.settings.version && game.status !== 'idle'
  )
  if (sameInstance) {
    toast(`实例 ${state.settings.version} 已经在运行，请先在下面把它关掉`, 'error')
    return
  }

  state.launch.status = 'launching'
  state.launch.cancelReady = false
  state.launch.crashed = false
  state.launch.error = ''
  state.launch.step = 0
  state.launch.percent = 0
  state.launch.indeterminate = true
  state.launch.sessionId = null
  updateLaunchAvailability()
  setSideState('busy', '正在启动', `${state.settings.version} · ${loaderDisplay(state.settings.loader)}`, 3)
  resetHud()
  showHud()
  setHudPhase(0, '正在准备启动', `${state.settings.version} · ${loaderDisplay(state.settings.loader)}`, true)

  try {
    const result = await invoke(api.launch())
    if (result?.sessionId) state.launch.sessionId = result.sessionId
  } catch (error) {
    state.launch.status = 'idle'
    updateLaunchAvailability()
    setSideState('error', '启动失败', error.message, 0)
    showHudError(error.message)
    toast(error.message, 'error')
  }
}

/* -------------------------------------------------------------------------- */
/* Settings                                                                    */
/* -------------------------------------------------------------------------- */

function applySettingsToUI() {
  if (!state.settings) return
  const settings = state.settings

  dom.windowWidth.value = String(settings.windowWidth)
  dom.windowHeight.value = String(settings.windowHeight)
  dom.fullscreen.checked = Boolean(settings.fullscreen)
  if (dom.collapseDelay) {
    const delay = Number(settings.collapseDelay)
    dom.collapseDelay.value = String(Number.isFinite(delay) ? delay : 3)
  }
  dom.gameChinese.checked = settings.gameChinese !== false
  dom.javaPath.value = settings.javaPath || ''
  dom.jvmArgs.value = settings.jvmArgs || ''
  dom.downloadSource.value = settings.downloadSource || ''
  if (dom.curseForgeApiKey) dom.curseForgeApiKey.value = settings.curseForgeApiKey || ''
  for (const id of ['isolationMode']) {
    dom[id].value = settings[id] === 'off' || settings[id] === 'all' ? settings[id] : 'modded'
  }
  dom.javaManualField.hidden = settings.javaMode !== 'manual'
  dom.javaSegments.forEach((button) => {
    button.classList.toggle('active', button.dataset.javaMode === settings.javaMode)
  })

  dom.uiScale.value = String(settings.uiScale ?? 100)
  dom.uiScaleValue.textContent = `${settings.uiScale ?? 100}%`
  dom.fontScale.value = String(settings.fontScale ?? 100)
  dom.fontScaleValue.textContent = `${settings.fontScale ?? 100}%`
  dom.accentColor.value = settings.accentColor || '#eef0ea'
  updateRangeFill(dom.uiScale)
  updateRangeFill(dom.fontScale)
  applyAppearanceSettings()
  invoke(api.setUiScale(settings.uiScale ?? 100)).catch(() => {})

  updateMemoryFields()
  updateSettingsMeta()
  updateHomeVersion()
}

function applyAppearanceSettings() {
  if (!state.settings) return
  const mode = state.settings.themeMode === 'light' ? 'light' : 'dark'
  state.settings.themeMode = mode
  document.documentElement.dataset.theme = mode
  dom.themeModeButtons.forEach((button) => {
    button.classList.toggle('active', button.dataset.themeMode === mode)
  })
  document.documentElement.style.setProperty(
    '--font-scale',
    String((Number(state.settings.fontScale) || 100) / 100)
  )
  applyThemeColor(state.settings.accentColor || '#eef0ea')
}

function applyThemeColor(color) {
  const hex = /^#[0-9a-fA-F]{6}$/.test(String(color)) ? color : '#eef0ea'
  const sourceRgb = hexToRgb(hex)
  let rgb = sourceRgb

  // A light UI needs a darker accent for white-on-accent controls and progress fills.
  // Keep the swatch showing the original color, but apply a contrast-safe variant.
  if (state.settings?.themeMode === 'light') {
    let amount = 0
    while (luminance(rgb) > 0.3 && amount < 0.84) {
      amount += 0.06
      rgb = mixRgb(sourceRgb, [0, 0, 0], amount)
    }
  }

  const appliedHex = rgbToHex(rgb)
  const ink = luminance(rgb) > 0.55 ? '#090a0a' : '#f2f3ef'
  const root = document.documentElement
  root.style.setProperty('--accent', appliedHex)
  root.style.setProperty('--accent-bright', rgbToHex(mixRgb(rgb, [255, 255, 255], 0.32)))
  root.style.setProperty('--accent-deep', rgbToHex(mixRgb(rgb, [0, 0, 0], 0.35)))
  root.style.setProperty('--accent-ink', ink)
  dom.accentColor.value = hex
  dom.accentColorValue.textContent = hex.toUpperCase()
  dom.themeSwatches.forEach((swatch) => {
    swatch.classList.toggle('active', swatch.dataset.accent.toLowerCase() === hex.toLowerCase())
  })
}

function luminance(rgb) {
  return (0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2]) / 255
}

function hexToRgb(hex) {
  return [
    parseInt(hex.slice(1, 3), 16),
    parseInt(hex.slice(3, 5), 16),
    parseInt(hex.slice(5, 7), 16)
  ]
}

function rgbToHex(rgb) {
  return `#${rgb.map((value) => Math.max(0, Math.min(255, Math.round(value))).toString(16).padStart(2, '0')).join('')}`
}

function mixRgb(from, to, amount) {
  return from.map((value, index) => value + (to[index] - value) * amount)
}

function updateMemoryFields() {
  if (!state.settings || !state.appInfo) return
  const totalMemoryMB = state.appInfo.totalMemoryMB || 8192
  const safeMax = Math.max(2048, Math.floor((totalMemoryMB - 2048) / 512) * 512)
  const sliderMax = Math.min(32768, Math.max(safeMax, 4096, Number(state.settings.maxMemory) || 0))
  const maxValue = Math.min(sliderMax, Number(state.settings.maxMemory) || 4096)
  const minMax = Math.max(1024, maxValue - 512)
  const minValue = Math.min(minMax, Number(state.settings.minMemory) || 1024)

  dom.maxMemory.max = String(sliderMax)
  dom.maxMemory.value = String(maxValue)
  dom.minMemory.max = String(minMax)
  dom.minMemory.value = String(minValue)
  dom.maxMemoryLimit.textContent = memoryLabel(sliderMax)
  dom.minMemoryLimit.textContent = memoryLabel(minMax)
  dom.systemMemory.textContent = `${Math.round(totalMemoryMB / 1024)} GB`
  dom.maxMemoryValue.textContent = `${maxValue} MB`
  dom.minMemoryValue.textContent = `${minValue} MB`
  updateRangeFill(dom.maxMemory)
  updateRangeFill(dom.minMemory)

  dom.homeMemory.textContent = memoryLabel(maxValue)
  dom.runtimeMemoryValue.textContent = String(Math.round((maxValue / 1024) * 10) / 10)
  dom.runtimeMemoryText.textContent = `${maxValue} MB 上限`
}

function memoryLabel(megabytes) {
  const value = Number(megabytes) || 0
  const gigabytes = value / 1024
  return Number.isInteger(gigabytes) ? `${gigabytes} GB` : `${gigabytes.toFixed(1)} GB`
}

function updateRangeFill(input) {
  const min = Number(input.min)
  const max = Number(input.max)
  const value = Number(input.value)
  const percent = max > min ? ((value - min) / (max - min)) * 100 : 0
  input.style.setProperty('--range-progress', `${Math.max(0, Math.min(100, percent))}%`)
}

function updateSettingsMeta() {
  if (!state.appInfo) return
  const info = state.appInfo
  dom.gameDirPath.textContent = info.gameDir
  dom.gameDirPath.title = info.gameDir
  dom.gameDirMode.textContent = info.gameDirIsCustom ? '自定义目录' : '默认目录'
  dom.gameDirMode.classList.toggle('custom', Boolean(info.gameDirIsCustom))
  if (!state.gameDirDirty) dom.gameDirInput.value = info.gameDir
  dom.gameDirInput.title = info.gameDir
  dom.gameDirInput.placeholder = info.defaultGameDir ? `默认：${info.defaultGameDir}` : '默认目录'

  const directoryBindings = [
    [dom.versionsDirPath, info.versionsDir],
    [dom.modsDirPath, info.modsDir],
    [dom.savesDirPath, info.savesDir],
    [dom.resourcepacksDirPath, info.resourcepacksDir],
    [dom.shaderpacksDirPath, info.shaderpacksDir],
    [dom.logsDirPath, info.logsDir],
    [dom.crashReportsDirPath, info.crashReportsDir],
    [dom.userDataPath, info.userData]
  ]
  for (const [element, value] of directoryBindings) {
    element.textContent = value || '—'
    element.title = value || ''
  }

  dom.aboutLauncher.textContent = `v${info.version}`
  dom.aboutPlatform.textContent = `${platformName(info.platform)} · ${info.arch}`
}

function updateStaticInfo() {
  if (!state.appInfo) return
  updateSettingsMeta()
  dom.systemMemory.textContent = `${Math.round(state.appInfo.totalMemoryMB / 1024)} GB`
}

function platformName(platform) {
  if (platform === 'win32') return 'Windows'
  if (platform === 'darwin') return 'macOS'
  if (platform === 'linux') return 'Linux'
  return platform
}

function queueSave(patch) {
  Object.assign(state.settings, patch)
  state.pendingSave = { ...state.pendingSave, ...patch }
  setSaveState('saving')
  clearTimeout(state.saveTimer)
  state.saveTimer = setTimeout(() => {
    state.saveTimer = null
    runSaveQueue()
  }, 360)
  updateHomeVersion()
}

function saveImmediate(patch) {
  Object.assign(state.settings, patch)
  state.pendingSave = { ...state.pendingSave, ...patch }
  clearTimeout(state.saveTimer)
  state.saveTimer = null
  return new Promise((resolve, reject) => {
    state.saveWaiters.push({ resolve, reject })
    runSaveQueue()
  })
}

async function runSaveQueue() {
  if (state.saving) return
  if (!Object.keys(state.pendingSave).length) {
    resolveSaveWaiters(true)
    return
  }

  state.saving = true
  setSaveState('saving')
  const patch = state.pendingSave
  state.pendingSave = {}
  let ok = true
  let failure = ''

  try {
    const data = await invoke(api.saveSettings(patch))
    state.settings = { ...state.settings, ...data }
    state.saveError = ''
    setSaveState('saved')
  } catch (error) {
    ok = false
    failure = error.message
    state.saveError = error.message
    setSaveState('error')
    toast(`设置保存失败：${error.message}`, 'error')
  } finally {
    state.saving = false
    updateHomeVersion()
    if (Object.keys(state.pendingSave).length) {
      runSaveQueue()
    } else {
      resolveSaveWaiters(ok, failure)
    }
  }
}

function resolveSaveWaiters(ok, failure = '') {
  const waiters = state.saveWaiters.splice(0)
  for (const waiter of waiters) {
    if (ok) waiter.resolve()
    else waiter.reject(new Error(failure || '设置保存失败'))
  }
}

function setSaveState(kind) {
  const labels = {
    saved: '已自动保存',
    saving: '正在保存…',
    error: '保存失败'
  }
  dom.saveState.className = `save-state ${kind === 'saved' ? '' : kind}`.trim()
  dom.saveState.innerHTML = '<svg><use href="#i-check"></use></svg>'
  dom.saveState.append(document.createTextNode(labels[kind] || labels.saved))
}

function handleLogout() {
  invoke(api.logout())
    .then(() => {
      state.account = null
      state.settings.username = ''
      state.onlineFace = ''
      renderAccount()
      loadSkin().catch(() => {})
      updateLaunchAvailability()
      toast('已退出当前账户。', 'success')
    })
    .catch((error) => toast(error.message, 'error'))
}

/* -------------------------------------------------------------------------- */
/* Account                                                                     */
/* -------------------------------------------------------------------------- */

function renderAccount() {
  const account = state.account
  const name = account?.name || '未登录'
  const typeText = accountTypeText(account)
  const shortType = accountShortText(account)

  dom.homeAccountName.textContent = name
  dom.homeAccountType.textContent = typeText
  dom.sideAccountName.textContent = name
  dom.sideAccountType.textContent = shortType
  dom.settingsAccountName.textContent = name
  dom.settingsAccountType.textContent = !account ? '登录后即可启动游戏' : typeText
  dom.settingsLogin.textContent = account ? '切换账户' : '登录账户'
  dom.settingsLogout.hidden = !account
  dom.modalAccountName.textContent = name
  dom.modalAccountType.textContent = typeText
  dom.modalAuthBadge.hidden = !account
  dom.modalAuthBadge.textContent =
    account?.type === 'msa' ? '正版' : account?.type === 'yggdrasil' ? '第三方' : '离线'
  dom.usernameInput.value = account?.type === 'crack' ? account.name : state.settings?.username || ''

  const seed = account?.uuid || account?.name || 'voxel-guest'
  // applyAvatar 现在要异步解码内嵌默认皮肤；失败时静默，不影响其它界面元素
  for (const element of [dom.homeAvatar, dom.sideAvatar, dom.settingsAvatar, dom.modalAvatar]) {
    applyAvatar(element, seed).catch(() => {})
  }
  updateTitlebarStatus()
  updateHomeVersion()
}

function updateTitlebarStatus() {
  const runningCount = (state.runningGames || []).length
  if (runningCount > 0 && state.launch.status !== 'launching') {
    dom.tbStatusDot.className = 'status-dot busy'
    dom.tbStatusText.textContent =
      runningCount > 1 ? `游戏运行中（${runningCount}）` : '游戏运行中'
    return
  }
  if (state.launch.status === 'launching') {
    dom.tbStatusDot.className = 'status-dot busy'
    dom.tbStatusText.textContent = '正在启动'
    return
  }
  if (state.launch.status === 'cancelling') {
    dom.tbStatusDot.className = 'status-dot warn'
    dom.tbStatusText.textContent = '正在取消启动'
    return
  }
  if (state.account) {
    dom.tbStatusDot.className = 'status-dot'
    dom.tbStatusText.textContent =
      state.account.type === 'msa'
        ? '正版在线'
        : state.account.type === 'yggdrasil'
          ? accountShortText(state.account)
          : '离线模式'
  } else {
    dom.tbStatusDot.className = 'status-dot warn'
    dom.tbStatusText.textContent = '未登录'
  }
}

function accountServerLabel(server) {
  if (!server) return 'Yggdrasil'
  try {
    const host = new URL(server).hostname.replace(/^www\./i, '')
    return /littleskin\.cn$/i.test(host) ? 'LittleSkin' : host
  } catch {
    return 'Yggdrasil'
  }
}

function accountTypeText(account) {
  if (!account) return '点击选择登录方式'
  if (account.type === 'msa') return 'Microsoft 正版账户'
  if (account.type === 'yggdrasil') return `${accountServerLabel(account.server)} · Yggdrasil`
  return '离线账户 · 本地游戏'
}

function accountShortText(account) {
  if (!account) return '点击登录账户'
  if (account.type === 'msa') return '正版在线'
  if (account.type === 'yggdrasil') return accountServerLabel(account.server)
  return '离线模式'
}

function openAccountModal() {
  dom.accountModal.hidden = false
  // 面板是 display:none 时 canvas 画出来是空白的，所以每次打开都重画一次皮肤预览
  renderSkinPresets()
  dom.loginError.hidden = true
  dom.loginError.textContent = ''
  dom.modalAuthBadge.hidden = !state.account
  const preferredTab =
    state.account?.type === 'msa'
      ? 'microsoft'
      : state.account?.type === 'yggdrasil'
        ? 'yggdrasil'
        : 'offline'
  switchAuthTab(preferredTab, false)
  setTimeout(() => {
    if (state.authTab === 'yggdrasil') {
      ;(dom.yggdrasilUsername.value ? dom.yggdrasilPassword : dom.yggdrasilUsername).focus()
    } else if (state.authTab === 'microsoft') {
      dom.microsoftLoginButton.focus()
    } else {
      dom.usernameInput.focus()
      dom.usernameInput.select()
    }
  }, 40)
}

function switchAuthTab(method, focus = true) {
  if (!['offline', 'microsoft', 'yggdrasil'].includes(method)) method = 'offline'
  state.authTab = method
  dom.authTabs.forEach((tab) => {
    tab.classList.toggle('active', tab.dataset.authTab === method)
    tab.setAttribute('aria-selected', tab.dataset.authTab === method ? 'true' : 'false')
  })
  dom.authPanes.forEach((pane) => {
    pane.hidden = pane.dataset.authPane !== method
  })
  dom.loginError.hidden = true
  if (!focus) return
  setTimeout(() => {
    if (method === 'yggdrasil') {
      ;(dom.yggdrasilUsername.value ? dom.yggdrasilPassword : dom.yggdrasilUsername).focus()
    } else if (method === 'microsoft') {
      dom.microsoftLoginButton.focus()
    } else {
      dom.usernameInput.focus()
    }
  }, 20)
}

function closeAccountModal(force = false) {
  if (state.loginBusy && !force) return
  dom.accountModal.hidden = true
  dom.yggdrasilPassword.value = ''
}

async function handleOfflineLogin() {
  if (state.loginBusy) return
  const username = dom.usernameInput.value.trim()
  if (!/^[a-zA-Z0-9_]{3,16}$/.test(username)) {
    showLoginError('用户名需为 3–16 位字母、数字或下划线。')
    return
  }

  setLoginBusy(true, 'offline')
  try {
    state.account = await invoke(api.loginOffline(username))
    state.settings.username = username
    renderAccount()
    loadSkin().catch(() => {})
    closeAccountModal(true)
    toast(`已登录离线账户 ${state.account.name}`, 'success')
    appendLog('INFO', `已切换到离线账户 ${state.account.name}。`)
  } catch (error) {
    showLoginError(error.message)
  } finally {
    setLoginBusy(false)
  }
}

async function handleMicrosoftLogin() {
  if (state.loginBusy) return
  setLoginBusy(true, 'microsoft')
  try {
    const email = String(dom.microsoftEmail?.value || '').trim()
    state.account = await invoke(api.loginMicrosoft(email))
    state.settings.username = ''
    renderAccount()
    loadSkin().catch(() => {})
    closeAccountModal(true)
    toast(`欢迎回来，${state.account.name}`, 'success')
    appendLog('INFO', `已通过 Microsoft 登录：${state.account.name}。`)
  } catch (error) {
    showLoginError(error.message)
  } finally {
    setLoginBusy(false)
  }
}

async function handleYggdrasilLogin() {
  if (state.loginBusy) return
  const serverUrl = dom.yggdrasilServer.value.trim()
  const username = dom.yggdrasilUsername.value.trim()
  const password = dom.yggdrasilPassword.value

  if (!serverUrl || !username || !password) {
    showLoginError('请填写服务器地址、用户名和密码。')
    return
  }

  setLoginBusy(true, 'yggdrasil')
  try {
    state.account = await invoke(api.loginYggdrasil({ serverUrl, username, password }))
    state.settings.username = ''
    dom.yggdrasilPassword.value = ''
    renderAccount()
    loadSkin().catch(() => {})
    closeAccountModal(true)
    const provider = accountServerLabel(state.account.server)
    toast(
      state.account.autoSelectedProfile
        ? `已登录 ${provider} 账户 ${state.account.name}，并自动选择第一个角色。`
        : `已登录 ${provider} 账户 ${state.account.name}`,
      'success'
    )
    appendLog('INFO', `已通过 ${provider} 登录：${state.account.name}。`)
  } catch (error) {
    showLoginError(error.message)
  } finally {
    setLoginBusy(false)
  }
}

function setLoginBusy(busy, source = 'offline') {
  state.loginBusy = busy
  dom.offlineLoginButton.disabled = busy
  dom.microsoftLoginButton.disabled = busy
  dom.yggdrasilLoginButton.disabled = busy
  dom.closeAccountModal.disabled = busy
  dom.authTabs.forEach((tab) => {
    tab.disabled = busy
  })

  if (!busy) {
    dom.offlineLoginButton.textContent = '使用离线账户'
    dom.microsoftLoginButton.querySelector('strong').textContent = '使用 Microsoft 账户登录'
    dom.yggdrasilLoginButton.textContent = '登录 LittleSkin'
    return
  }

  dom.offlineLoginButton.textContent = source === 'offline' ? '正在登录…' : '使用离线账户'
  dom.microsoftLoginButton.querySelector('strong').textContent =
    source === 'microsoft' ? '正在等待 Microsoft 登录…' : '使用 Microsoft 账户登录'
  dom.yggdrasilLoginButton.textContent =
    source === 'yggdrasil' ? '正在验证第三方账户…' : '登录 LittleSkin'
}

function showLoginError(message) {
  dom.loginError.hidden = false
  dom.loginError.textContent = message
}

async function applyAvatar(element, seed) {
  if (!element) return
  // 优先级：上传的皮肤 > 在线皮肤（Microsoft / Yggdrasil）> 内置默认皮肤
  //
  // 注意：skinDataUrl / onlineFace 拿到的是**整张 64×64 皮肤图**，
  // 直接当头像背景会显示成"皮肤展开图"。所有来源都要先裁出 8×8 头部。
  const key = String(seed || 'voxel-guest')

  if (state.skinDataUrl || state.onlineFace) {
    const faceKey = `face:${state.onlineFace || state.skinDataUrl}`
    if (avatarCache.has(faceKey)) {
      element.style.backgroundImage = `url("${avatarCache.get(faceKey)}")`
      return
    }
    element.style.backgroundImage = 'none'
    const url = state.onlineFace || state.skinDataUrl
    const face = await headFromSkinUrl(url)
    avatarCache.set(faceKey, face)
    if (element.isConnected) element.style.backgroundImage = `url("${face}")`
    return
  }

  if (avatarCache.has(key)) {
    element.style.backgroundImage = `url("${avatarCache.get(key)}")`
    return
  }

  // 首次需要解码内嵌皮肤图，是异步的；先给个占位避免闪空
  element.style.backgroundImage = 'none'
  const dataUrl = await createAvatarDataUrl(key)
  avatarCache.set(key, dataUrl)
  if (element.isConnected) element.style.backgroundImage = `url("${dataUrl}")`
}

/**
 * 从一张皮肤图（data URL 或 URL）里裁出头部。
 *
 * 在线账户拿回来的是整张皮肤，直接铺满头像会变成展开图——必须取 (8,8) 的 8×8 区域。
 * Crafatar 的 ?overlay 接口本身已经是头像，尺寸、内容都还需要再裁一次才统一。
 */
async function headFromSkinUrl(url) {
  const img = await new Promise((resolve) => {
    const el = new Image()
    el.onload = () => resolve(el)
    el.onerror = () => resolve(null)
    el.src = url
  })
  const canvas = document.createElement('canvas')
  canvas.width = 64
  canvas.height = 64
  const ctx = canvas.getContext('2d')
  ctx.imageSmoothingEnabled = false

  if (!img) {
    ctx.fillStyle = '#3a3d3a'
    ctx.fillRect(0, 0, 64, 64)
    return canvas.toDataURL('image/png')
  }

  // 已经是 8×8 或更小的图（如 Crafatar 小尺寸头像）：直接等比放大
  if (img.width <= 8 || img.height <= 8) {
    ctx.drawImage(img, 0, 0, img.width, img.height, 0, 0, 64, 64)
    return canvas.toDataURL('image/png')
  }

  // 标准皮肤：头在 (8,8)；64×64 的还有 (40,8) 的头盔层
  ctx.drawImage(img, 8, 8, 8, 8, 0, 0, 64, 64)
  if (img.width >= 64 && img.height >= 32) {
    ctx.drawImage(img, 40, 8, 8, 8, 0, 0, 64, 64)
  }
  return canvas.toDataURL('image/png')
}

/**
 * 上传皮肤只对在线账户（Microsoft / Yggdrasil）有意义——
 * 离线账户的皮肤不会在游戏里生效，只能选内置的 Steve / Alex。
 */
function updateSkinActionsVisibility() {
  // 与 Windows 原生版及后端权限保持一致：仅离线账户可上传/清除，其余账户按钮保留但置灰。
  const offline = Boolean(state.account && state.account.type === 'crack')
  for (const button of [dom.uploadSkin, dom.clearSkin]) {
    if (!button) continue
    button.hidden = false
    button.disabled = !offline
    button.title = offline ? '' : '仅离线账户可以上传或清除自定义皮肤'
  }
}

/**
 * 皮肤模型选择：Steve（经典 4px 手臂）或 Alex（纤细 3px 手臂）。
 *
 * 没用自定义皮肤时，头像直接用内嵌的同款默认皮肤；选中的模型会写进账户元数据，
 * 以后接入 authlib-injector 之类的代理时，游戏内就能按这个模型加载。
 */
const SKIN_PRESET_LABELS = { steve: 'Steve', alex: 'Alex' }

function renderSkinPresets() {
  const model = state.skinModel === 'alex' ? 'alex' : 'steve'
  document.querySelectorAll('[data-skin-preset]').forEach((button) => {
    button.classList.toggle('active', button.dataset.skinPreset === model)
  })
  // 两个按钮里各画一张头部预览。图片可能还没解码完，所以每次都以当前缓存重画，
  // 不能靠 dataset 标记跳过——否则先渲染的那次失败后就再也不会更新了。
  document.querySelectorAll('[data-skin-face]').forEach((holder) => {
    const name = holder.dataset.skinFace
    const canvas = drawSkinHead(name === 'alex' ? 'skin-alex.png' : 'skin-steve.png')
    holder.replaceChildren(canvas)
  })
}

/** 从皮肤图裁 8×8 头部放大成 32×32 的 canvas（给预览用，同步画不阻塞）。 */
function drawSkinHead(assetName, size = 32) {
  const canvas = document.createElement('canvas')
  canvas.width = size
  canvas.height = size
  const ctx = canvas.getContext('2d')
  ctx.imageSmoothingEnabled = false
  ctx.fillStyle = '#3a3d3a'
  ctx.fillRect(0, 0, size, size)

  const img = skinImageCache.get(assetName)
  if (img) {
    ctx.drawImage(img, 8, 8, 8, 8, 0, 0, size, size)
    if (img.height >= 16) ctx.drawImage(img, 40, 8, 8, 8, 0, 0, size, size)
  }
  return canvas
}

async function chooseSkinModel(model) {
  if (model !== 'steve' && model !== 'alex') return
  try {
    const info = await invoke(api.setSkinModel(model))
    state.skinModel = info?.model === 'alex' ? 'alex' : 'steve'
    // 换模型后，没自定义皮肤时头像也跟着换
    if (!state.skinDataUrl) {
      for (const [key] of avatarCache) avatarCache.delete(key)
    }
    renderSkinPresets()
    renderAccount()
    setSkinFeedback(`已切换到 ${SKIN_PRESET_LABELS[state.skinModel]} 模型`, 'ok')
  } catch (error) {
    setSkinFeedback(error.message, 'error')
  }
}

/** Load the uploaded skin (if any) and the online player face, then refresh every avatar. */
async function loadSkin() {
  try {
    const info = await invoke(api.getSkin())
    // 后端返回 { model, custom, dataUrl }；自定义皮肤为空时由前端用内嵌默认皮肤
    state.skinDataUrl = info?.custom ? info.dataUrl || '' : ''
    state.skinModel = info?.model === 'alex' ? 'alex' : 'steve'
  } catch {
    state.skinDataUrl = ''
    state.skinModel = 'steve'
  }
  renderSkinPresets()
  try {
    // 在线头像要联网（Microsoft 走 Crafatar，Yggdrasil 走站点签名纹理）。
    // 给它 6 秒上限：网络不通时不能让启动界面一直等，超时就回退默认皮肤。
    state.onlineFace = (await withTimeout(invoke(api.getAccountFace()), 6000)) || ''
  } catch {
    state.onlineFace = ''
  }
  renderAccount()
  updateSkinActionsVisibility()
}

/** 给 Promise 套一个超时，超时后 reject。 */
function withTimeout(promise, ms) {
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error('timeout')), ms)
    promise.then(
      (value) => {
        clearTimeout(timer)
        resolve(value)
      },
      (error) => {
        clearTimeout(timer)
        reject(error)
      }
    )
  })
}

function setSkinFeedback(text, kind = '') {
  if (!dom.skinFeedback) return
  dom.skinFeedback.textContent = text
  dom.skinFeedback.className = `directory-feedback ${kind}`.trim()
}

async function handleUploadSkin() {
  if (!state.account || state.account.type !== 'crack') {
    setSkinFeedback('仅离线账户可以上传自定义皮肤。', 'error')
    updateSkinActionsVisibility()
    return
  }
  dom.uploadSkin.disabled = true
  try {
    const result = await invoke(api.uploadSkin())
    if (!result) {
      setSkinFeedback('')
      return
    }
    state.skinDataUrl = result.dataUrl || ''
    renderAccount()
    updateSkinActionsVisibility()
    setSkinFeedback(`已应用皮肤 ${result.name}`, 'ok')
  } catch (error) {
    setSkinFeedback(error.message, 'error')
  } finally {
    updateSkinActionsVisibility()
  }
}

async function handleClearSkin() {
  if (!state.account || state.account.type !== 'crack') {
    setSkinFeedback('仅离线账户可以清除自定义皮肤。', 'error')
    updateSkinActionsVisibility()
    return
  }
  try {
    await invoke(api.clearSkin())
    state.skinDataUrl = ''
    renderAccount()
    updateSkinActionsVisibility()
    setSkinFeedback('已恢复默认头像')
  } catch (error) {
    setSkinFeedback(error.message, 'error')
  }
}

/**
 * 默认皮肤：用户没上传时用内嵌的史蒂夫 / 爱丽克丝。
 *
 * 早期版本按账户名哈希随机二选一，现在改成"跟随用户在账户面板里选的模型"
 * （state.skinModel）。这样上传皮肤界面里选了哪个，头像就是哪个，行为可预期。
 */
const DEFAULT_SKINS = ['skin-steve.png', 'skin-alex.png']

/** 皮肤图 URL（由 exe 内嵌资源提供）与解码后的缓存。 */
const skinImageCache = new Map()

function defaultSkinName() {
  return state.skinModel === 'alex' ? 'skin-alex.png' : 'skin-steve.png'
}

/** 启动时把两张默认皮肤解码进缓存，之后画头像 / 预览都是同步的，不会闪空。 */
function preloadSkinImages() {
  for (const name of DEFAULT_SKINS) {
    if (skinImageCache.has(name)) continue
    const img = new Image()
    img.onload = () => {
      skinImageCache.set(name, img)
      // 图到位后重画预设预览与头像。所有头像/预览都走 drawSkinHead / createAvatarDataUrl，
      // 它们只读缓存，所以这里只需触发一次重绘。
      renderSkinPresets()
      if (!state.skinDataUrl && !state.onlineFace) renderAccount()
    }
    img.onerror = () => {
      // 记成 null 避免无限重试；drawSkinHead 会退化成纯色块
      skinImageCache.set(name, null)
    }
    img.decoding = 'sync'
    img.src = name
  }
}

/**
 * 从皮肤图里裁出头部，放大成头像。
 * 64×64 皮肤的头部 8×8 区域在 (8,8)；老式 64×32 皮肤在 (8,8) 也一样。
 * 叠一层头盔层（40,8 的 8×8，可能全透明），没有就跳过。
 */
async function createAvatarDataUrl(seed) {
  const name = defaultSkinName()

  // 两张默认皮肤在启动时预加载（见 preloadSkinImages），这里通常直接命中缓存
  let image = skinImageCache.get(name)
  if (!image) {
    image = await new Promise((resolve) => {
      const img = new Image()
      img.onload = () => resolve(img)
      img.onerror = () => resolve(null)
      img.src = name
    })
    skinImageCache.set(name, image)
  }

  const canvas = document.createElement('canvas')
  canvas.width = 64
  canvas.height = 64
  const ctx = canvas.getContext('2d')
  ctx.imageSmoothingEnabled = false

  // 拿不到图时退回纯色底，至少不是空白
  if (!image) {
    ctx.fillStyle = '#3a3d3a'
    ctx.fillRect(0, 0, 64, 64)
    return canvas.toDataURL('image/png')
  }

  // 头（8×8）放大 8 倍铺满
  ctx.drawImage(image, 8, 8, 8, 8, 0, 0, 64, 64)
  // 头盔层叠加（有就盖上去，没有也不影响）
  if (image.height >= 16) {
    ctx.drawImage(image, 40, 8, 8, 8, 0, 0, 64, 64)
  }
  return canvas.toDataURL('image/png')
}

function hashString(value) {
  let hash = 2166136261
  for (let i = 0; i < value.length; i++) {
    hash ^= value.charCodeAt(i)
    hash = Math.imul(hash, 16777619)
  }
  return hash >>> 0
}

/* -------------------------------------------------------------------------- */
/* Game events                                                                 */
/* -------------------------------------------------------------------------- */

function handleGameState(data) {
  if (!data) return
  const sessions = Array.isArray(data.sessions) ? data.sessions : []
  state.runningGames = sessions
  renderRunningGames()

  // 只跟踪自己发起的那一个会话；其它会话在前端只体现为"列表里有几个游戏在跑"
  let mine = state.launch.sessionId
    ? sessions.find((item) => item.sessionId === state.launch.sessionId)
    : null
  // 事件可能比 game_launch 的返回值先到：这时认领一个刚进入 launching 的会话
  if (!mine && state.launch.status === 'launching') {
    mine = sessions.find((item) => item.status === 'launching')
    if (mine) state.launch.sessionId = mine.sessionId
  }
  const wasRunning = state.launch.status === 'running'
  state.launch.status = mine ? mine.status || 'launching' : 'idle'
  state.launch.cancelReady =
    state.launch.status === 'launching' || state.launch.status === 'cancelling'
  updateLaunchAvailability()
  updateTitlebarStatus()

  if (mine && state.launch.status === 'running' && !wasRunning) {
    state.launch.step = 4
    markHudRunning()
    finishDownloadTask('launch', 'done')
  }
  if (sessions.length > 0) {
    const names = sessions.map((item) => item.name || item.id).join('、')
    setSideState('success', '游戏运行中', names, 100)
  } else if (state.launch.status === 'launching') {
    setSideState('busy', '正在启动', state.settings.version, 5)
  } else if (state.launch.status === 'cancelling') {
    setSideState('busy', '正在取消启动', '正在停止下载与安装', 0)
  } else if (state.launch.status === 'idle' && !state.launch.crashed) {
    if (!state.launch.error) setSideState('idle', '准备就绪', '等待开始新的冒险', 0)
  }
}

/* 正在运行的游戏列表（可以同时开多个） */
function renderRunningGames() {
  const box = dom.runningGames
  if (!box) return
  const list = state.runningGames || []
  box.replaceChildren()
  box.hidden = list.length === 0
  if (!list.length) return

  for (const game of list) {
    const row = document.createElement('div')
    row.className = 'running-game'

    const info = document.createElement('div')
    info.className = 'running-game-info'
    const name = document.createElement('span')
    name.className = 'running-game-name'
    name.textContent = game.name || game.id || '游戏'
    const meta = document.createElement('span')
    meta.className = 'running-game-meta'
    const parts = [
      game.status === 'launching' ? '启动中' : '运行中',
      loaderDisplay(game.loader || 'vanilla')
    ]
    if (game.pid) parts.push(`PID ${game.pid}`)
    meta.textContent = parts.filter(Boolean).join(' · ')
    info.append(name, meta)

    const close = document.createElement('button')
    close.className = 'ghost-btn small running-game-close'
    close.type = 'button'
    close.textContent = game.status === 'launching' ? '取消' : '关闭'
    close.onclick = () => closeRunningGame(game)

    row.append(info, close)
    box.append(row)
  }
}

async function closeRunningGame(game) {
  if (!game || !game.sessionId) return
  try {
    const result = await invoke(api.closeGame(game.sessionId))
    if (!result?.ok) toast('这个游戏已经不在运行了', 'info')
    if (game.sessionId === state.launch.sessionId && game.status === 'launching') {
      state.launch.status = 'cancelling'
      updateLaunchAvailability()
    }
  } catch (error) {
    toast(`关闭失败：${error.message}`, 'error')
  }
}

function handleGamePhase(data) {
  if (!data || state.launch.status === 'cancelling') return
  if (data.sessionId && state.launch.sessionId && data.sessionId !== state.launch.sessionId) return
  state.launch.step = Number(data.step) || 0
  const indeterminate = !data.done && data.key !== 'download'
  setHudPhase(data.step, data.label || '正在处理', data.detail || '', indeterminate)
  const progress = data.done ? 100 : Math.min(96, 8 + state.launch.step * 20)
  setSideState('busy', data.label || '正在启动', data.detail || state.settings.version, progress)
  // 进入下载阶段时在左侧列表登记一个"启动下载"任务
  if (data.key === 'download' && !data.done) {
    setDownloadTask('launch', {
      kind: 'launch',
      name: `启动 ${data.detail || state.settings.version}`,
      detail: '检查游戏文件…',
      percent: 0,
      status: 'downloading'
    })
  }
}

function handleGameProgress(data) {
  if (!data || state.launch.status === 'cancelling') return
  if (data.sessionId && state.launch.sessionId && data.sessionId !== state.launch.sessionId) return
  if (data.stage === 'download') {
    if (data.finished) {
      setHudProgress(100, false, '游戏文件下载完成', '', '')
      setSideState('busy', '正在安装', '游戏文件下载完成', 90)
      return
    }
    const percent = Math.max(0, Math.min(100, Number(data.percent) || 0))
    state.launch.percent = percent
    state.launch.indeterminate = false
    const totalBytes = data.overallTotalBytes ?? data.totalBytes
    const downloadedBytes = data.overallDownloadedBytes ?? data.downloadedBytes
    const files = data.overallTotalFiles
      ? `${data.overallDownloadedFiles || 0}/${data.overallTotalFiles} 个文件`
      : `${formatBytes(downloadedBytes)} / ${formatBytes(totalBytes)}`
    const detail = `${data.typeLabel || '游戏组件'} · ${files} · ${formatBytes(downloadedBytes)} / ${formatBytes(totalBytes)}`
    setHudProgress(percent, false, detail, `${formatSpeed(data.speed)}/s`, `${Math.round(percent)}%`)
    setSideState('busy', '正在下载游戏文件', data.typeLabel || '获取文件', 8 + percent * 0.82)
    dom.hudTitle.textContent = `正在下载 ${data.typeLabel || '游戏组件'}`
  } else if (data.indeterminate) {
    setHudProgress(null, true, data.detail || '正在处理', '', '')
  }
}

function handleGameCancelled(data) {
  state.launch.status = 'idle'
  state.launch.cancelReady = false
  state.launch.error = ''
  state.launch.crashed = false
  state.launch.indeterminate = false
  clearTimeout(state.hudTimer)
  dom.launchHud.hidden = true
  dom.hudPill.hidden = true
  state.launch.hudCollapsed = false
  updateLaunchAvailability()
  updateTitlebarStatus()
  setSideState('idle', '准备就绪', '等待开始新的冒险', 0)
  toast('已取消游戏启动。')
}

function handleGameError(data) {
  if (data?.sessionId && state.launch.sessionId && data.sessionId !== state.launch.sessionId) {
    // 其它会话的启动失败不该把界面切到失败态，列表会自己更新
    if (data?.message) toast(data.message, 'error')
    return
  }
  state.launch.status = 'idle'
  state.launch.error = data?.message || '启动失败'
  state.launch.indeterminate = false
  state.launch.sessionId = null
  updateLaunchAvailability()
  showHudError(state.launch.error)
  setSideState('error', '启动失败', state.launch.error, 0)
  updateTitlebarStatus()
  toast(state.launch.error, 'error')
}

function handleGameCrash(data) {
  state.launch.crashed = true
  const message = `游戏异常退出${data?.code != null ? `（代码 ${data.code}）` : ''}`
  state.launch.error = message
  showHudError(message)
  setSideState('error', '游戏异常退出', '查看日志以获取更多信息', 0)
  toast(`${message}，详细原因请查看日志。`, 'error')
}

function handleGameClosed(data) {
  const code = data?.code
  const sid = data?.sessionId
  if (sid) {
    state.runningGames = (state.runningGames || []).filter((item) => item.sessionId !== sid)
    renderRunningGames()
  }
  const isMine = !sid || !state.launch.sessionId || sid === state.launch.sessionId
  if (!isMine) {
    // 只是别的游戏退出了：不动当前会话的界面
    if (!state.runningGames.length && state.launch.status === 'idle') {
      setSideState('idle', '准备就绪', '等待开始新的冒险', 0)
    }
    loadVersions(false).catch(() => {})
    return
  }
  const wasCrashed = state.launch.crashed
  state.launch.status = 'idle'
  state.launch.sessionId = null
  state.launch.percent = 100
  state.launch.indeterminate = false
  updateLaunchAvailability()
  updateTitlebarStatus()
  finishDownloadTask('launch', 'done')
  if (state.runningGames.length) {
    setSideState('success', '游戏运行中',
      state.runningGames.map((item) => item.name || item.id).join('、'), 100)
  } else {
    setSideState('idle', '准备就绪', '等待开始新的冒险', 0)
  }

  if (!wasCrashed) {
    if (code === 0 || code === null) {
      dom.hudPill.querySelector('.status-dot').className = 'status-dot'
      dom.launchHud.className = 'launch-hud'
      dom.hudKicker.textContent = 'SESSION ENDED'
      dom.hudTitle.textContent = '游戏已退出'
      dom.hudDetail.textContent = code === 0 ? '本次游戏正常结束' : '游戏进程已结束'
      dom.hudPercent.textContent = '100%'
      dom.hudSpeed.textContent = ''
      dom.hudRetry.hidden = true
      markHudComplete()
      dom.hudPill.hidden = true
      dom.launchHud.hidden = false
      state.launch.hudCollapsed = false
      clearTimeout(state.hudTimer)
      state.hudTimer = setTimeout(() => {
        if (state.launch.status === 'idle' && !state.launch.hudCollapsed) collapseHud()
      }, 4200)
      toast(code === 0 ? '游戏已正常退出。' : '游戏已退出。', 'success')
    } else {
      const message = `游戏进程异常退出（代码 ${code}）`
      state.launch.error = message
      showHudError(message)
      toast(message, 'error')
    }
  }

  state.launch.crashed = false
  loadVersions(false).catch(() => {})
}

function resetHud() {
  clearTimeout(state.hudTimer)
  dom.launchHud.className = 'launch-hud'
  dom.launchHud.hidden = false
  dom.hudPill.hidden = true
  dom.hudKicker.textContent = 'LAUNCH SEQUENCE'
  dom.hudTitle.textContent = '正在准备启动'
  dom.hudPercent.textContent = '0%'
  dom.hudDetail.textContent = '正在初始化'
  dom.hudSpeed.textContent = ''
  dom.hudBar.style.width = '0%'
  dom.hudBar.parentElement.className = 'hud-track'
  dom.hudRetry.hidden = true
  state.launch.hudCollapsed = false
  state.launch.indeterminate = true
  updateHudPhases(0)
}

function setHudPhase(step, label, detail, indeterminate) {
  if (state.launch.hudCollapsed) {
    dom.hudPillText.textContent = label || '正在启动'
    dom.hudPill.hidden = false
  } else {
    dom.launchHud.hidden = false
  }
  dom.hudTitle.textContent = label || '正在启动'
  dom.hudDetail.textContent = detail || ''
  dom.hudKicker.textContent = 'LAUNCH SEQUENCE'
  if (indeterminate) {
    dom.hudBar.parentElement.className = 'hud-track indeterminate'
    dom.hudBar.style.width = '35%'
    dom.hudPercent.textContent = '…'
  } else {
    dom.hudBar.parentElement.className = 'hud-track'
  }
  updateHudPhases(Number(step) || 0)
}

function setHudProgress(percent, indeterminate, detail, speed, label) {
  dom.hudDetail.textContent = detail || ''
  dom.hudSpeed.textContent = speed || ''
  if (indeterminate || percent === null) {
    dom.hudBar.parentElement.className = 'hud-track indeterminate'
    dom.hudBar.style.width = '35%'
    dom.hudPercent.textContent = '…'
    return
  }
  const value = Math.max(0, Math.min(100, Number(percent) || 0))
  state.launch.percent = value
  state.launch.indeterminate = false
  dom.hudBar.parentElement.className = 'hud-track'
  dom.hudBar.style.width = `${value}%`
  dom.hudPercent.textContent = label || `${Math.round(value)}%`
  dom.hudPillPercent.textContent = `${Math.round(value)}%`
}

function updateHudPhases(step) {
  const items = Array.from(dom.hudPhases.querySelectorAll('[data-hud-step]'))
  items.forEach((item, index) => {
    item.classList.toggle('active', index === step)
    item.classList.toggle('done', index < step)
  })
}

function markHudRunning() {
  state.launch.status = 'running'
  dom.launchHud.className = 'launch-hud running'
  if (state.launch.hudCollapsed) {
    dom.hudPill.hidden = false
    dom.hudPillText.textContent = '游戏运行中'
    dom.hudPillPercent.textContent = ''
  } else {
    dom.launchHud.hidden = false
    dom.hudPill.hidden = true
  }
  dom.hudKicker.textContent = 'MINECRAFT IS RUNNING'
  dom.hudTitle.textContent = '游戏已启动'
  dom.hudDetail.textContent = `${state.settings.version} · ${loaderDisplay(state.settings.loader)}`
  dom.hudPercent.textContent = '100%'
  dom.hudSpeed.textContent = ''
  dom.hudBar.parentElement.className = 'hud-track'
  dom.hudBar.style.width = '100%'
  dom.hudRetry.hidden = true
  updateHudPhases(5)

  // 游戏已经进主菜单：按设置里的秒数把面板收掉、顺带最小化窗口，
  // 别让启动面板一直压在界面上。0 表示不自动收起。
  clearTimeout(state.hudTimer)
  const delay = Number(state.settings?.collapseDelay ?? 3)
  if (Number.isFinite(delay) && delay > 0) {
    state.hudTimer = setTimeout(() => {
      if (state.launch.status !== 'running') return
      collapseHud()
      dom.hudPill.hidden = true
      api.minimizeWindow().catch(() => {})
    }, delay * 1000)
  }
}

function markHudComplete() {
  dom.hudBar.parentElement.className = 'hud-track'
  dom.hudBar.style.width = '100%'
  updateHudPhases(5)
}

function showHudError(message) {
  clearTimeout(state.hudTimer)
  dom.launchHud.hidden = false
  dom.hudPill.hidden = true
  state.launch.hudCollapsed = false
  dom.launchHud.className = 'launch-hud error'
  dom.hudKicker.textContent = 'LAUNCH FAILED'
  dom.hudTitle.textContent = '启动没有完成'
  dom.hudDetail.textContent = message
  dom.hudPercent.textContent = '—'
  dom.hudSpeed.textContent = ''
  dom.hudBar.parentElement.className = 'hud-track error'
  dom.hudBar.style.width = '100%'
  dom.hudRetry.hidden = false
  dom.hudPillText.textContent = '启动失败'
  dom.hudPill.querySelector('.status-dot').className = 'status-dot error'
}

function showHud() {
  clearTimeout(state.hudTimer)
  dom.launchHud.hidden = false
  dom.hudPill.hidden = true
  state.launch.hudCollapsed = false
  dom.hudPill.querySelector('.status-dot').className = 'status-dot'
}

function collapseHud() {
  if (dom.launchHud.hidden) return
  dom.launchHud.hidden = true
  state.launch.hudCollapsed = true
  if (state.launch.status === 'running') {
    dom.hudPillText.textContent = '游戏运行中'
    dom.hudPillPercent.textContent = ''
  } else if (state.launch.status === 'launching') {
    dom.hudPillText.textContent = '正在启动'
    dom.hudPillPercent.textContent = `${Math.round(state.launch.percent)}%`
  } else if (state.launch.error) {
    dom.hudPillText.textContent = '启动失败'
    dom.hudPillPercent.textContent = ''
  } else {
    dom.hudPillText.textContent = '本次会话已结束'
    dom.hudPillPercent.textContent = ''
  }
  dom.hudPill.hidden = false
}

/* -------------------------------------------------------------------------- */
/* 下载任务（左侧多任务列表 + 终止）                                            */
/* -------------------------------------------------------------------------- */

// 注册/更新一个下载任务。patch 可覆盖 name / detail / percent / speed / status 等。
function setDownloadTask(id, patch = {}) {
  const existing = state.downloads.get(id)
  const task = existing ? { ...existing, ...patch, id } : {
    id,
    kind: 'version',
    name: id,
    detail: '',
    percent: 0,
    speed: 0,
    status: 'downloading',
    ...patch
  }
  state.downloads.set(id, task)
  renderDownloads()
}

// 结束一个任务：标记状态，几秒后从列表移除。
function finishDownloadTask(id, status = 'done') {
  const task = state.downloads.get(id)
  if (task) {
    task.status = status
    if (status === 'cancelled') task.detail = '已取消'
    if (status === 'done' && task.percent < 100) task.percent = 100
    renderDownloads()
    setTimeout(() => {
      state.downloads.delete(id)
      renderDownloads()
    }, 2500)
  }
}

function cancelDownload(id) {
  const task = state.downloads.get(id)
  if (!task) return
  if (task.status === 'cancelled' || task.status === 'done' || task.status === 'error') return
  task.status = 'cancelling'
  task.detail = '正在终止…'
  renderDownloads()
  api.cancelDownload(id).catch(() => {})
}

function formatSpeed(bps) {
  const n = Number(bps) || 0
  return n > 0 ? formatBytes(n) : '0 B'
}

function renderDownloads() {
  const list = dom.downloadsList
  if (!list) return
  const tasks = Array.from(state.downloads.values()).filter(
    (t) => t.status !== 'done' || state.downloads.get(t.id)
  )
  // 只显示仍在进行 / 刚结束待移除的
  const active = Array.from(state.downloads.values())
  if (active.length === 0) {
    list.hidden = true
    dom.sideStatusText.hidden = false
    return
  }
  list.hidden = false
  dom.sideStatusText.hidden = true
  list.replaceChildren()
  for (const task of active) {
    const row = document.createElement('div')
    row.className = 'download-row'

    const head = document.createElement('div')
    head.className = 'download-row-head'

    const title = document.createElement('span')
    title.className = 'download-row-title'
    title.textContent = task.name
    head.append(title)

    if (task.status === 'downloading' || task.status === 'extracting' || task.status === 'cancelling') {
      const cancelBtn = document.createElement('button')
      cancelBtn.className = 'download-cancel'
      cancelBtn.type = 'button'
      cancelBtn.setAttribute('aria-label', '终止下载')
      cancelBtn.textContent = '✕'
      cancelBtn.onclick = () => cancelDownload(task.id)
      head.append(cancelBtn)
    }

    const detail = document.createElement('div')
    detail.className = 'download-row-detail'
    let detailText = task.detail || ''
    if (task.status === 'downloading' && task.percent != null) {
      const parts = []
      if (task.detail) parts.push(task.detail)
      parts.push(`${Math.round(task.percent)}%`)
      if (task.speed) parts.push(`${formatSpeed(task.speed)}/s`)
      detailText = parts.join(' · ')
    }
    detail.textContent = detailText
    if (task.status === 'cancelled') detail.classList.add('muted')
    if (task.status === 'error') detail.classList.add('error')

    const bar = document.createElement('div')
    bar.className = 'download-row-bar'
    const fill = document.createElement('i')
    const pct = task.status === 'cancelled' ? 0 : Math.max(0, Math.min(100, task.percent || 0))
    fill.style.width = `${pct}%`
    if (task.status === 'error') fill.style.background = 'linear-gradient(90deg,#b94d4d,#ff8585)'
    bar.append(fill)

    row.append(head, detail, bar)
    list.append(row)
  }
}

// 把后端 progress 事件里的字段换算成下载任务的展示字段。
function applyProgressToTask(taskId, data) {
  const task = state.downloads.get(taskId)
  if (!task) return
  if (data.stage === 'done') {
    task.status = 'done'
    task.percent = 100
    task.detail = '安装完成'
    renderDownloads()
    return
  }
  if (data.stage === 'prepare') {
    task.status = 'downloading'
    task.percent = 0
    task.detail = data.name ? `准备安装 ${data.name}…` : '准备安装…'
    renderDownloads()
    return
  }
  if (data.stage === 'extract') {
    task.status = 'extracting'
    task.detail = `解压中… ${data.detail || ''}`
    task.percent = Number(data.percent) || task.percent
  } else {
    const percent = Math.max(0, Math.min(100, Number(data.percent) || 0))
    task.percent = percent
    task.speed = data.speed || 0
    if (data.finished) {
      task.status = 'extracting'
      task.detail = '下载完成，正在安装…'
    } else {
      task.status = 'downloading'
      const total = data.overallTotalBytes ?? data.totalBytes
      const done = data.overallDownloadedBytes ?? data.downloadedBytes
      const files = data.overallTotalFiles
        ? `${data.overallDownloadedFiles || 0}/${data.overallTotalFiles} 个文件`
        : total ? `${formatBytes(done)} / ${formatBytes(total)}` : ''
      const label = data.typeLabel || (data.fileName ? String(data.fileName).split(/[\\/]/).pop() : '下载中')
      task.detail = files ? `${label} · ${files}` : label
    }
  }
  renderDownloads()
}

function setSideState(kind, label, detail, progress) {
  dom.sideStatusLabel.textContent = label
  dom.sideStatusText.textContent = detail || ''
  const dot = dom.sideStatusLabel.parentElement.querySelector('.status-dot')
  dot.className = 'status-dot'
  if (kind === 'busy') dot.classList.add('busy')
  if (kind === 'success') dot.classList.add('busy')
  if (kind === 'error') dot.classList.add('error')
  if (kind === 'idle') dot.classList.remove('busy')
  dom.sideProgress.style.width = `${Math.max(0, Math.min(100, Number(progress) || 0))}%`
  if (kind === 'error') dom.sideProgress.style.background = 'linear-gradient(90deg, #b94d4d, #ff8585)'
  else dom.sideProgress.style.background = ''
  updateTitlebarStatus()
}

/* -------------------------------------------------------------------------- */
/* Logs                                                                        */
/* -------------------------------------------------------------------------- */

function appendLog(level, message, time) {
  if (!message) return
  const normalized = String(level || 'INFO').toUpperCase()
  const entry = {
    level: normalized,
    message: String(message),
    time: time || new Date().toISOString()
  }
  state.logs.push(entry)
  if (state.logs.length > 1200) state.logs.shift()

  const empty = dom.logConsole.querySelector('.console-empty')
  if (empty) empty.remove()

  const nearBottom =
    dom.logConsole.scrollHeight - dom.logConsole.scrollTop - dom.logConsole.clientHeight < 60
  const row = renderLogEntry(entry)
  dom.logConsole.append(row)
  while (dom.logConsole.childElementCount > 1200) dom.logConsole.firstElementChild?.remove()
  dom.logCount.textContent = `${state.logs.length} 条记录`

  if (nearBottom || state.page === 'logs') {
    dom.logConsole.scrollTop = dom.logConsole.scrollHeight
  }

  if (state.page !== 'logs' && !['DEBUG', 'INFO'].includes(normalized)) dom.logLiveDot.hidden = false
}

function renderLogEntry(entry) {
  const row = document.createElement('div')
  const level = entry.level.toLowerCase()
  row.className = `log-line ${['info', 'warn', 'error', 'game', 'debug'].includes(level) ? level : 'info'}`

  const time = document.createElement('span')
  time.className = 'log-time'
  time.textContent = formatTime(entry.time)
  const badge = document.createElement('span')
  badge.className = 'log-level'
  badge.textContent = entry.level
  const message = document.createElement('span')
  message.className = 'log-message'
  message.textContent = entry.message

  row.append(time, badge, message)
  return row
}

function formatTime(value) {
  const date = value ? new Date(value) : new Date()
  if (Number.isNaN(date.getTime())) return '--:--:--'
  return date.toLocaleTimeString('zh-CN', { hour12: false })
}

function renderLogEmpty() {
  const wrap = document.createElement('div')
  wrap.className = 'console-empty'
  const strong = document.createElement('strong')
  strong.textContent = '还没有运行记录'
  const span = document.createElement('span')
  span.textContent = '启动游戏后，这里会实时显示下载、Java 与游戏输出。'
  wrap.append(strong, span)
  dom.logConsole.replaceChildren(wrap)
  dom.logCount.textContent = '0 条记录'
}

function clearLogs() {
  state.logs = []
  dom.logConsole.replaceChildren()
  renderLogEmpty()
  dom.logLiveDot.hidden = true
  toast('本次运行日志已清空。', 'success')
}

async function copyLogs() {
  const text = state.logs
    .map((entry) => `[${formatTime(entry.time)}] [${entry.level}] ${entry.message}`)
    .join('\n')
  if (!text) {
    toast('当前没有可复制的日志。', 'error')
    return
  }

  try {
    await navigator.clipboard.writeText(text)
    toast('日志已复制到剪贴板。', 'success')
  } catch {
    const textarea = document.createElement('textarea')
    textarea.value = text
    textarea.style.position = 'fixed'
    textarea.style.opacity = '0'
    document.body.append(textarea)
    textarea.select()
    document.execCommand('copy')
    textarea.remove()
    toast('日志已复制到剪贴板。', 'success')
  }
}

/* -------------------------------------------------------------------------- */
/* Helpers                                                                     */
/* -------------------------------------------------------------------------- */

async function openPath(target) {
  try {
    await invoke(api.openPath(target))
  } catch (error) {
    toast(error.message, 'error')
  }
}

function unwrap(result) {
  if (!result || typeof result !== 'object') throw new Error('启动器没有返回有效数据。')
  if (!result.ok) throw new Error(result.error || '操作失败。')
  return result.data
}

function invoke(promise) {
  return Promise.resolve(promise).then((result) => unwrap(result))
}

function toast(message, kind = 'info') {
  if (!message) return
  const duplicate = Array.from(dom.toastStack.children).some(
    (item) => item.dataset.message === String(message) && item.dataset.kind === kind
  )
  if (duplicate) return
  const element = document.createElement('div')
  element.className = `toast ${kind}`
  element.dataset.message = String(message)
  element.dataset.kind = kind
  const dot = document.createElement('span')
  dot.className = 'toast-dot'
  const text = document.createElement('span')
  text.textContent = message

  element.append(dot, text)
  dom.toastStack.append(element)
  while (dom.toastStack.childElementCount > 4) dom.toastStack.firstElementChild?.remove()

  const remove = () => {
    element.classList.add('leaving')
    setTimeout(() => element.remove(), 220)
  }
  setTimeout(remove, kind === 'error' ? 5200 : 3200)
}

function formatBytes(value) {
  const bytes = Number(value) || 0
  if (bytes < 1024) return `${bytes} B`
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KB`
  if (bytes < 1024 * 1024 * 1024) return `${(bytes / 1024 / 1024).toFixed(1)} MB`
  return `${(bytes / 1024 / 1024 / 1024).toFixed(2)} GB`
}

function formatSpeed(value) {
  const bytes = Number(value) || 0
  if (!bytes) return '0 B'
  if (bytes < 1024) return `${bytes} B`
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(0)} KB`
  return `${(bytes / 1024 / 1024).toFixed(1)} MB`
}
