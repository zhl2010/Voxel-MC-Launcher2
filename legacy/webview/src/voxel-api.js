/*
 * Voxel Launcher —— Tauri 前端适配层
 *
 * 职责：启动器原生桥接层，把 `window.voxel` 的方法名、参数顺序和返回形状
 *      原样保留，内部改用原生进程通信。
 *      因此 renderer 侧的 app.js 一行都不用改，重构的爆炸半径被限制在这一层以下。
 *
 * 设计约束：
 *  1. 所有真实调用都走 invoke，Rust 是唯一数据源，这里不做业务计算。
 *  2. 后端尚未实现的命令以"安全兜底值" resolve，而不是 reject —— 旧 preload 的语义是
 *     invoke 失败即抛错，但骨架期大量命令还没接线，一旦抛错 app.js 会整体停在 boot 遮罩。
 *     兜底让 UI 先站起来，同时把缺失的命令打日志，便于逐模块补齐。
 *  3. 事件沿用旧名字（game:event / window:state），payload 形状不变。
 */
(function () {
  'use strict'

  var GAME_EVENTS = new Set([
    'state',
    'phase',
    'progress',
    'log',
    'error',
    'closed',
    'crash',
    'cancelled'
  ])

  var tauri = window.__TAURI__ || null
  var core = tauri && tauri.core ? tauri.core : null
  var eventApi = tauri && tauri.event ? tauri.event : null

  /*
   * 三套传输层（信封完全一致，所以 app.js 一行都不用改）：
   *   - Windows：WebView2 的 postMessage；
   *   - Linux：WebKitGTK 的 window.webkit.messageHandlers.voxel；
   *   - Tauri 宿主：invoke。
   */
  var webview = window.chrome && window.chrome.webview ? window.chrome.webview : null
  var webkit =
    window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.voxel
      ? window.webkit.messageHandlers.voxel
      : null
  var sequence = 0
  var pending = Object.create(null)
  var localHandlers = Object.create(null)

  function hostInvoke(send) {
    return function (command, args) {
      return new Promise(function (resolve, reject) {
        var id = ++sequence
        pending[id] = { resolve: resolve, reject: reject }
        try {
          send({ id: id, cmd: command, args: args })
        } catch (error) {
          delete pending[id]
          reject(error)
        }
      })
    }
  }

  var webviewInvoke = hostInvoke(function (message) { webview.postMessage(message) })
  var webkitInvoke = hostInvoke(function (message) { webkit.postMessage(message) })

  function emitLocal(name, payload) {
    var list = localHandlers[name]
    if (!list) return
    for (var i = 0; i < list.length; i++) {
      try {
        list[i](payload)
      } catch (error) {
        console.error('[voxel] 事件处理异常：', name, error)
      }
    }
  }

  function dispatchMessage(message) {
    if (!message || typeof message !== 'object') return

    if (message.type === 'event') {
      emitLocal(message.event, message.payload)
      return
    }

    var waiter = pending[message.id]
    if (!waiter) return
    delete pending[message.id]
    if (message.ok) waiter.resolve(message.data)
    else waiter.reject(new Error(message.error || '操作失败。'))
  }

  if (webview) {
    webview.addEventListener('message', function (event) { dispatchMessage(event.data) })
  }

  if (webkit) {
    // 原生侧注入的 __voxelFlush 会把加载完成前收到的消息排队后一次性交给我们
    var installWebkitReceive = function (receive) {
      if (typeof window.__voxelFlush === 'function') {
        window.__voxelFlush(receive)
        return
      }
      window.__voxelReceive = function (text) {
        try {
          receive(JSON.parse(text))
        } catch (error) {
          console.error('[voxel] 消息解析失败', error)
        }
      }
    }
    installWebkitReceive(function (payload) {
      if (typeof payload === 'string') {
        try {
          payload = JSON.parse(payload)
        } catch (error) {
          console.error('[voxel] 消息解析失败', error)
          return
        }
      }
      dispatchMessage(payload)
    })

    // WebKitGTK 不支持 -webkit-app-region/drag，只能把标题栏拖拽区转成原生移动
    document.addEventListener('mousedown', function (event) {
      if (event.button !== 0) return
      var node = event.target
      while (node && node !== document.body) {
        if (node.classList && node.classList.contains('titlebar-drag')) {
          call('window_drag', {
            button: event.button,
            x: event.screenX,
            y: event.screenY
          })
          return
        }
        node = node.parentNode
      }
    })
  }

  /* 与 config-store.js 的 DEFAULT_SETTINGS 保持逐字段一致，保证首次渲染不崩。 */
  var DEFAULT_SETTINGS = {
    username: '',
    version: '',
    loader: 'vanilla',
    loaderVersion: '',
    minMemory: 1024,
    maxMemory: 4096,
    windowWidth: 1280,
    windowHeight: 720,
    fullscreen: false,
    collapseDelay: 3,
    javaMode: 'auto',
    javaPath: '',
    jvmArgs: '',
    uiScale: 100,
    fontScale: 100,
    accentColor: '#eef0ea',
    themeMode: 'light',
    gameDir: '',
    proxyUrl: '',
    mirrorMojang: true,
    mirrorFabric: true,
    mirrorForge: true,
    mirrorNeoForge: true,
    forceLocal: false,
    isolationMode: 'modded',
    downloadSource: '',
    lastPlayed: ''
  }

  /** 未接线命令的兜底返回值，按命令名分组。 */
  var FALLBACKS = {
    app_bootstrap: {
      settings: DEFAULT_SETTINGS,
      account: null,
      gameState: { status: 'idle', current: null, account: null },
      appInfo: {
        version: '0.1.0',
        chrome: '—',
        node: '—',
        platform: 'win32',
        arch: 'x64',
        gameDir: '',
        defaultGameDir: '',
        gameDirIsCustom: false,
        versionsDir: '',
        instanceDir: '',
        dataDir: ''
      }
    },
    versions_list: { latest: { release: '', snapshot: '' }, versions: [], source: 'local', error: null },
    loaders_list: {
      vanilla: { type: 'vanilla', label: '原版', version: '', detail: '', available: true }
    },
    mods_search: { hits: [], total: 0, page: 1, pageSize: 20 },
    mods_installed: [],
    game_state: { status: 'idle', current: null, account: null },
    settings_save: DEFAULT_SETTINGS,
    ui_set_scale: 100
  }

  function fallbackFor(command) {
    return Object.prototype.hasOwnProperty.call(FALLBACKS, command) ? FALLBACKS[command] : null
  }

  /**
   * 统一的 invoke 包装。
   *
   * 关键：旧 main.js 的 `handle()` 把所有 IPC 结果包成 `{ ok, data }` / `{ ok, error }`，
   * 而 app.js 的 `invoke()` 会先 `unwrap()` 再取 `result.data`。所以这一层必须原样
   * 复刻那个信封 —— 否则前端拿到的是一坨裸数据，`result.ok` 为 undefined，
   * 直接抛"操作失败。"，整个初始化卡在 boot 遮罩上。
   *
   * 命令未接线时的处理：有兜底值就当作成功返回（让 UI 先站起来），
   * 没有兜底值就返回 `{ ok: false }`，让前端弹出明确提示而不是静默失效。
   */
  function call(command, args) {
    var payload = args === undefined ? {} : args
    var transport

    if (webview) {
      transport = webviewInvoke(command, payload)
    } else if (webkit) {
      transport = webkitInvoke(command, payload)
    } else if (core && typeof core.invoke === 'function') {
      transport = core.invoke(command, payload)
    } else {
      console.warn('[voxel] 宿主传输层缺失（既没有 chrome.webview，也没有 __TAURI__）')
      transport = Promise.reject(new Error('宿主传输层缺失'))
    }

    return transport
      .then(function (value) {
        return { ok: true, data: value }
      })
      .catch(function (error) {
        console.warn('[voxel] 命令未实现或执行失败：', command, error)
        if (Object.prototype.hasOwnProperty.call(FALLBACKS, command)) {
          return { ok: true, data: FALLBACKS[command], fallback: true }
        }
        return { ok: false, error: (error && error.message) || '该功能尚未接入原生后端（' + command + '）' }
      })
  }

  /* ---------------------------- 事件订阅 ---------------------------- */

  function listen(name, handler) {
    if (webview || webkit) {
      if (!localHandlers[name]) localHandlers[name] = []
      var bucket = localHandlers[name]
      bucket.push(handler)
      return function () {
        var index = bucket.indexOf(handler)
        if (index >= 0) bucket.splice(index, 1)
      }
    }

    if (!eventApi || typeof eventApi.listen !== 'function') return function () {}
    var stop = null
    eventApi
      .listen(name, function (e) {
        handler(e && e.payload)
      })
      .then(function (unlisten) {
        stop = unlisten
      })
      .catch(function (error) {
        console.warn('[voxel] 事件订阅失败：', name, error)
      })
    return function () {
      if (stop) stop()
    }
  }

  /* ------------------------- 对外暴露的 API ------------------------- */

  var api = {
    platform: 'win32',

    /* 应用与配置 */
    bootstrap: function () {
      return call('app_bootstrap')
    },
    getInfo: function () {
      return call('app_info')
    },
    saveSettings: function (patch) {
      return call('settings_save', { patch: patch })
    },
    setUiScale: function (value) {
      return call('ui_set_scale', { value: value })
    },

    /* 版本与加载器 */
    getVersions: function (force) {
      return call('versions_list', { force: Boolean(force) })
    },
    getLoaders: function (mcVersion, versionType) {
      return call('loaders_list', { mcVersion: mcVersion, versionType: versionType })
    },
    installLoader: function (payload) {
      return call('loader_install', { payload: payload })
    },
    installVersion: function (versionId) {
      return call('versions_install', { versionId: versionId })
    },
    deleteVersion: function (versionId, cascade) {
      return call('versions_delete', { versionId: versionId, cascade: !!cascade })
    },
    makeVersionsIndependent: function () {
      return call('versions_make_independent', {})
    },
    createInstance: function (payload) {
      return call('versions_create_instance', {
        source: payload.source,
        name: payload.name || ''
      })
    },
    getVersionMeta: function () {
      return call('versions_meta')
    },
    renameVersion: function (versionId, displayName, icon) {
      return call('versions_rename', { versionId: versionId, displayName: displayName, icon: icon })
    },
    setVersionIcon: function (versionId) {
      return call('versions_set_icon', { versionId: versionId })
    },
    setVersionIsolation: function (versionId, mode) {
      return call('versions_set_isolation', { versionId: versionId, mode: mode })
    },
    getVersionIcon: function (versionId) {
      return call('versions_icon', { versionId: versionId })
    },
    openVersionFolder: function (versionId) {
      return call('versions_open_folder', { versionId: versionId })
    },

    /* 模组 */
    searchMods: function (payload) {
      return call('mods_search', { payload: payload })
    },
    installMod: function (payload) {
      return call('mods_install', { payload: payload })
    },
    chooseModDir: function (currentDir) {
      return call('mods_choose_dir', { currentDir: currentDir })
    },
    getModVersions: function (payload) {
      return call('mods_versions', { payload: payload })
    },
    getModIcon: function (payload) {
      return call('mods_icon', { payload: payload })
    },
    getInstalledMods: function (versionId) {
      return call('mods_installed', { versionId: versionId || '' })
    },
    /* 本地内容管理：模组 / 资源包 / 光影 */
    listLocalContent: function (payload) {
      return call('mods_local_list', { payload: payload })
    },
    setContentEnabled: function (payload) {
      return call('mods_set_enabled', { payload: payload })
    },
    removeContent: function (payload) {
      return call('mods_remove', { payload: payload })
    },
    openContentFolder: function (payload) {
      return call('mods_open_folder', {
        projectType: payload.projectType || 'mod',
        targetVersionId: payload.targetVersionId || ''
      })
    },
    /* 加载器版本列表（新建实例时挑选） */
    getLoaderVersions: function (mcVersion, loader) {
      return call('loaders_versions', { mcVersion: mcVersion, loader: loader })
    },
    /* 整合包 */
    pickModpack: function () {
      return call('modpack_pick')
    },
    importModpack: function (payload) {
      return call('modpack_import', { payload: payload })
    },
    installModpack: function (payload) {
      return call('modpack_install', { payload: payload })
    },
    listModpacks: function () {
      return call('modpack_list')
    },

    /* 账户 */
    loginOffline: function (username) {
      return call('auth_offline', { username: username })
    },
    loginMicrosoft: function (email) {
      return call('auth_microsoft', { email: String(email || '').trim() })
    },
    loginYggdrasil: function (credentials) {
      return call('auth_yggdrasil', { credentials: credentials })
    },
    logout: function () {
      return call('auth_logout')
    },
    getSkin: function () {
      return call('skin_get')
    },
    setSkinModel: function (model) {
      return call('skin_set_model', { model: model })
    },
    getAccountFace: function () {
      return call('skin_face')
    },
    uploadSkin: function () {
      return call('skin_upload')
    },
    clearSkin: function () {
      return call('skin_clear')
    },

    /* 启动与校验 */
    launch: function () {
      return call('game_launch')
    },
    verifyFiles: function (versionId) {
      return call('game_verify', { versionId: versionId })
    },
    cancelLaunch: function () {
      return call('game_cancel')
    },
    cancelDownload: function (taskId) {
      return call('download_cancel', { taskId: taskId })
    },
    getGameState: function () {
      return call('game_state')
    },

    /* 目录与系统 */
    chooseJava: function () {
      return call('dialog_choose_java')
    },
    chooseGameDir: function () {
      return call('directories_choose_game')
    },
    setGameDir: function (value) {
      return call('directories_set_game_dir', { value: value })
    },
    openPath: function (target) {
      return call('app_open_path', { target: target })
    },

    /* 窗口控制 */
    minimizeWindow: function () {
      return call('window_minimize')
    },
    closeGame: function (sessionId) {
      return call('game_close', { sessionId: sessionId })
    },
    toggleMaximizeWindow: function () {
      return call('window_toggle_maximize')
    },
    toggleFullScreen: function () {
      return call('window_toggle_fullscreen')
    },
    closeWindow: function () {
      return call('window_close')
    },

    onWindowState: function (callback) {
      return listen('window:state', function (payload) {
        if (payload) callback(payload)
      })
    },

    onGameEvent: function (callback) {
      return listen('game:event', function (payload) {
        if (!payload || !GAME_EVENTS.has(payload.type)) return
        callback(payload)
      })
    }
  }

  Object.defineProperty(window, 'voxel', {
    value: api,
    writable: false,
    configurable: false,
    enumerable: true
  })

  /*
   * 全局错误兜底：把任何未捕获的 JS 异常打到启动遮罩上，而不是让界面永远
   * 停在"正在唤醒方块世界…"。app.js 的 init() 如果在 setBoot 之前抛错，
   * 没有这层兜底用户只会看到一个转不完的加载页，根本不知道哪里坏了。
   */
  function showBootErrorText(message) {
    try {
      var text = document.getElementById('bootText')
      var retry = document.getElementById('bootRetry')
      if (text) text.textContent = '启动出错：' + String(message)
      if (retry) retry.hidden = false
    } catch (e) {
      // 兜底本身不能再抛
    }
  }

  window.addEventListener('error', function (event) {
    var msg = event && event.message ? event.message : '未知错误'
    if (event && event.filename) msg += '（' + event.filename + ':' + event.lineno + '）'
    console.error('[voxel] 全局错误：', event)
    showBootErrorText(msg)
  })

  window.addEventListener('unhandledrejection', function (event) {
    var reason = event && event.reason
    var msg = reason && reason.message ? reason.message : String(reason)
    console.error('[voxel] 未处理的 Promise 拒绝：', reason)
    showBootErrorText(msg)
  })
})()
