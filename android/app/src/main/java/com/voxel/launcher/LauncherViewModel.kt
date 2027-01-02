package com.voxel.launcher

import android.app.Application
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.voxel.launcher.data.AccountProfile
import com.voxel.launcher.data.AppPage
import com.voxel.launcher.data.ContentDependency
import com.voxel.launcher.data.ContentItem
import com.voxel.launcher.data.ContentManager
import com.voxel.launcher.data.ContentType
import com.voxel.launcher.data.ContentVersion
import com.voxel.launcher.data.InstalledContent
import com.voxel.launcher.data.InstalledModpack
import com.voxel.launcher.data.LaunchPlan
import com.voxel.launcher.data.LaunchPlanner
import com.voxel.launcher.data.LoaderInstaller
import com.voxel.launcher.data.LogRow
import com.voxel.launcher.data.ManifestData
import com.voxel.launcher.bridge.CryptoBridge
import com.voxel.launcher.data.MicrosoftAuthService
import com.voxel.launcher.runtime.AndroidRuntimeManager
import com.voxel.launcher.data.MinecraftInstaller
import com.voxel.launcher.data.MinecraftService
import com.voxel.launcher.data.MinecraftVersion
import com.voxel.launcher.data.OfflineAccount
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.UUID

class LauncherViewModel(app: Application) : AndroidViewModel(app) {
    private val prefs = app.getSharedPreferences("voxel_android", 0)
    private val service = MinecraftService()
    private val microsoftService = MicrosoftAuthService()
    private val installer by lazy { MinecraftInstaller(File(storagePath)) }
    private val loaderInstaller by lazy { LoaderInstaller(File(storagePath)) }
    private val contentManager by lazy { ContentManager(File(storagePath)) }
    private val runtimeManager by lazy { AndroidRuntimeManager(getApplication()) }
    private val timeFormat = SimpleDateFormat("HH:mm:ss", Locale.getDefault())

    var page by mutableStateOf(AppPage.Home)
    var versions by mutableStateOf<List<MinecraftVersion>>(emptyList())
    var versionsLoading by mutableStateOf(false)
    var versionsError by mutableStateOf<String?>(null)
    var latestRelease by mutableStateOf("")
    var latestSnapshot by mutableStateOf("")
    var selectedVersionId by mutableStateOf<String?>(null)
    var installedVersions by mutableStateOf<Set<String>>(emptySet())

    var contentType by mutableStateOf(ContentType.Mod)
    var contentQuery by mutableStateOf("")
    var contentItems by mutableStateOf<List<ContentItem>>(emptyList())
    var contentTotal by mutableStateOf(0)
    var contentPage by mutableStateOf(1)
    var contentLoading by mutableStateOf(false)
    var contentError by mutableStateOf<String?>(null)

    var account by mutableStateOf<AccountProfile?>(null)
    var msLoginPending by mutableStateOf(false)
    var msStatus by mutableStateOf("")
    var msEmailHint by mutableStateOf(prefs.getString("msEmailHint", "").orEmpty())
    var yggLoginPending by mutableStateOf(false)
    var yggError by mutableStateOf<String?>(null)
    var yggServer by mutableStateOf(prefs.getString("extServer", "https://littleskin.cn/api/yggdrasil").orEmpty())
    var msUserCode by mutableStateOf("")
    var msVerifyUrl by mutableStateOf("")
    var msMessage by mutableStateOf("")
    var msError by mutableStateOf<String?>(null)
    private var msJob: Job? = null
    @Volatile private var msCancelRequested = false
    var logs by mutableStateOf<List<LogRow>>(emptyList())
    var notice by mutableStateOf<String?>(null)
    var showAgreement by mutableStateOf(!prefs.getBoolean("gplAccepted", false))

    var installRunning by mutableStateOf(false)
    var installVersionId by mutableStateOf<String?>(null)
    var installStage by mutableStateOf("")
    var installDetail by mutableStateOf("")
    var installProgress by mutableStateOf(0)

    private var installJob: Job? = null
    @Volatile private var installCancelRequested = false

    var loaderInstallRunning by mutableStateOf(false)
    var loaderInstallVersionId by mutableStateOf<String?>(null)
    var loaderInstallStage by mutableStateOf("")
    var loaderInstallDetail by mutableStateOf("")
    var loaderInstallProgress by mutableStateOf(0)
    private var loaderInstallJob: Job? = null
    @Volatile private var loaderInstallCancelRequested = false

    var pickerItem by mutableStateOf<ContentItem?>(null)
    var pickerVersions by mutableStateOf<List<ContentVersion>>(emptyList())
    var pickerVersionsLoading by mutableStateOf(false)
    var pickerVersionsError by mutableStateOf<String?>(null)
    var pickerSelectedVersionId by mutableStateOf<String?>(null)
    var pickerDependencies by mutableStateOf<List<ContentDependency>>(emptyList())
    var pickerDepsLoading by mutableStateOf(false)
    var pickerCanGoBack by mutableStateOf(false)
    private var pickerBackStack: List<ContentItem> = emptyList()
    private var pickerRequest = 0
    private var dependencyRequest = 0

    var contentInstallRunning by mutableStateOf(false)
    var contentInstallStage by mutableStateOf("")
    var contentInstallDetail by mutableStateOf("")
    var contentInstallProgress by mutableStateOf(0)
    private var contentInstallJob: Job? = null
    @Volatile private var contentInstallCancelRequested = false

    var installedContent by mutableStateOf<Map<String, List<InstalledContent>>>(emptyMap())
    var installedModpacks by mutableStateOf<List<InstalledModpack>>(emptyList())
    var lastLaunchPlan by mutableStateOf<LaunchPlan?>(null)
    private var contentRequest = 0

    var runtimeInstallRunning by mutableStateOf(false)
    var runtimeInstallVersion by mutableStateOf<Int?>(null)
    var runtimeInstallStage by mutableStateOf("")
    var runtimeInstallDetail by mutableStateOf("")
    var runtimeInstallProgress by mutableStateOf(0)
    var installedRuntimes by mutableStateOf<List<Int>>(emptyList())
    private var runtimeInstallJob: Job? = null
    @Volatile private var runtimeInstallCancelRequested = false

    val storagePath: String
        get() = File(getApplication<Application>().filesDir, "minecraft").absolutePath

    val runtimePath: String
        get() = File(getApplication<Application>().filesDir, "runtime").absolutePath

    val runtimeReady: Boolean
        get() = runtimeManager.installedVersions().isNotEmpty()

    init {
        val savedType = prefs.getString("accountType", "offline") ?: "offline"
        if (savedType == "msa" || savedType == "yggdrasil") {
            val name = prefs.getString("accountName", "").orEmpty()
            val uuid = prefs.getString("accountUuid", "").orEmpty()
            if (name.isNotEmpty() && uuid.isNotEmpty()) {
                account = AccountProfile(
                    username = name,
                    uuid = uuid,
                    type = savedType,
                    accessToken = prefs.getString("msAccessToken", "").orEmpty(),
                    refreshToken = prefs.getString("msRefreshToken", "").orEmpty(),
                    expiresAt = prefs.getLong("msExpiresAt", 0),
                    server = prefs.getString("extServer", "").orEmpty(),
                )
            }
        } else {
            val saved = prefs.getString("offlineName", null)
            if (!saved.isNullOrBlank()) {
                account = AccountProfile(saved, offlineUuid(saved), "offline")
            }
        }
        refreshInstalled()
        refreshInstalledContent()
        installedRuntimes = runtimeManager.installedVersions()
        loadVersions()
        searchContent(reset = true)
    }

    private fun offlineUuid(name: String): String = CryptoBridge.offlineUuid(name)

    fun refreshInstalled() {
        val dir = File(storagePath, "versions")
        installedVersions = dir.listFiles()?.filter { it.isDirectory }?.map { it.name }?.toSet().orEmpty()
    }

    fun loadVersions() {
        if (versionsLoading) return
        versionsLoading = true
        versionsError = null
        viewModelScope.launch {
            val result = runCatching { withContext(Dispatchers.IO) { service.fetchManifest() } }
            result.onSuccess { manifest: ManifestData ->
                versions = manifest.versions
                latestRelease = manifest.latestRelease
                latestSnapshot = manifest.latestSnapshot
                if (selectedVersionId.isNullOrBlank()) selectedVersionId = manifest.latestRelease
                addLog("INFO", "版本清单已同步，共 " + manifest.versions.size + " 个版本")
            }.onFailure { error ->
                versionsError = error.message ?: "版本清单加载失败"
                addLog("ERROR", "版本清单加载失败：" + versionsError)
            }
            versionsLoading = false
            refreshInstalled()
        }
    }

    fun selectVersion(id: String) {
        selectedVersionId = id
    }

    private fun refreshInstalledContent() {
        installedContent = ContentType.entries.associate { it.key to contentManager.list(it.key) }
        installedModpacks = contentManager.listModpacks()
    }

    fun deleteInstalledModpack(modpack: InstalledModpack) {
        val ok = runCatching { contentManager.deleteModpack(modpack) }.getOrElse { error ->
            notice = "删除整合包失败：" + (error.message ?: "未知错误")
            return
        }
        refreshInstalledContent()
        if (ok) {
            addLog("INFO", "已删除整合包实例：" + modpack.name)
            notice = "已删除整合包 " + modpack.name
        } else {
            notice = "删除整合包失败：" + modpack.name
        }
    }

    fun deleteInstalledContent(type: String, row: InstalledContent) {
        val ok = runCatching { contentManager.delete(type, row) }.getOrElse { error ->
            notice = "删除失败：" + (error.message ?: "未知错误")
            return
        }
        refreshInstalledContent()
        if (ok) {
            addLog("INFO", "已删除本地内容：" + row.name)
            notice = "已删除 " + row.name
        } else {
            notice = "删除失败：" + row.name
        }
    }

    fun selectContentType(type: ContentType) {
        if (type == contentType) return
        contentType = type
        contentPage = 1
        contentItems = emptyList()
        contentTotal = 0
        searchContent(reset = true)
    }

    fun submitContentSearch() {
        contentPage = 1
        contentItems = emptyList()
        contentTotal = 0
        searchContent(reset = true)
    }

    fun searchContent(reset: Boolean) {
        if (reset) contentPage = 1
        val page = contentPage
        val request = ++contentRequest
        contentLoading = true
        contentError = null
        val query = contentQuery
        val type = contentType
        viewModelScope.launch {
            val result = runCatching {
                withContext(Dispatchers.IO) {
                    service.searchModrinth(query, type, PAGE_SIZE, (page - 1) * PAGE_SIZE)
                }
            }
            if (request != contentRequest) return@launch
            result.onSuccess { res ->
                contentTotal = maxOf(res.total, (page - 1) * PAGE_SIZE + res.items.size)
                contentItems = res.items
            }.onFailure { error ->
                contentError = error.message ?: "搜索失败"
                addLog("ERROR", "搜索 " + type.label + " 失败：" + contentError)
            }
            contentLoading = false
        }
    }

    fun nextContentPage() {
        if (contentLoading) return
        if (contentPage * PAGE_SIZE >= contentTotal) return
        contentPage += 1
        searchContent(reset = false)
    }

    fun prevContentPage() {
        if (contentLoading || contentPage <= 1) return
        contentPage -= 1
        searchContent(reset = false)
    }

    fun loginOffline(rawName: String): Boolean {
        val name = rawName.trim()
        if (!Regex("^[A-Za-z0-9_]{3,16}$").matches(name)) {
            notice = "离线用户名需为 3–16 位字母、数字或下划线"
            return false
        }
        val uuid = offlineUuid(name)
        account = AccountProfile(name, uuid, "offline")
        prefs.edit()
            .putString("accountType", "offline")
            .putString("offlineName", name)
            .remove("accountName").remove("accountUuid")
            .remove("msAccessToken").remove("msRefreshToken").remove("msExpiresAt")
            .apply()
        addLog("INFO", "已切换离线账户：" + name)
        notice = "已登录离线账户 " + name
        return true
    }

    fun loginYggdrasil(server: String, username: String, password: String) {
        if (yggLoginPending) return
        yggLoginPending = true
        yggError = null
        yggServer = server.trim().ifEmpty { "https://littleskin.cn/api/yggdrasil" }
        viewModelScope.launch {
            val result = runCatching {
                withContext(Dispatchers.IO) { microsoftService.yggdrasilLogin(yggServer, username, password) }
            }
            result.onSuccess { profile ->
                yggLoginPending = false
                account = profile
                prefs.edit()
                    .putString("accountType", "yggdrasil")
                    .putString("accountName", profile.username)
                    .putString("accountUuid", profile.uuid)
                    .putString("msAccessToken", profile.accessToken)
                    .putString("extServer", profile.server)
                    .remove("msRefreshToken")
                    .remove("msExpiresAt")
                    .apply()
                addLog("INFO", "外置登录成功：" + profile.username + " @ " + profile.server)
                notice = "外置登录成功：" + profile.username
            }.onFailure { error ->
                yggLoginPending = false
                yggError = error.message ?: "外置登录失败"
                addLog("ERROR", "外置登录失败：" + yggError)
            }
        }
    }

    fun startMicrosoftLogin(emailHint: String) {
        if (msLoginPending) return
        msLoginPending = true
        msError = null
        msUserCode = ""
        msVerifyUrl = ""
        msMessage = ""
        msStatus = "正在申请 Microsoft 设备码…"
        msCancelRequested = false
        val hint = emailHint.trim()
        msEmailHint = hint
        prefs.edit().putString("msEmailHint", hint).apply()
        msJob = viewModelScope.launch {
            val result = runCatching {
                withContext(Dispatchers.IO) {
                    val code = microsoftService.startDeviceCode(hint)
                    viewModelScope.launch(Dispatchers.Main.immediate) {
                        msUserCode = code.userCode
                        msVerifyUrl = code.verificationUri
                        msMessage = code.message
                        runCatching {
                            val clipboard = getApplication<Application>().getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                            clipboard.setPrimaryClip(ClipData.newPlainText("Microsoft device code", code.userCode))
                        }
                        msStatus = "设备码已复制到剪贴板，正在打开微软官方登录页…"
                        // 邮箱已作为 login_hint 提交给微软；设备码就绪后直接打开官方登录页，
                        // 用户只需确认账号/完成验证，不必手动找网址。
                        val opened = runCatching {
                            getApplication<Application>().startActivity(
                                Intent(Intent.ACTION_VIEW, Uri.parse(code.verificationUri)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                            )
                            true
                        }.getOrDefault(false)
                        if (opened) {
                            msStatus = if (hint.isNotEmpty()) "已打开微软官方登录页，邮箱 " + hint + " 已作为登录提示提交"
                            else "已打开微软官方登录页，请完成登录"
                        }
                    }
                    microsoftService.completeLogin(code,
                        onStatus = { status ->
                            viewModelScope.launch(Dispatchers.Main.immediate) { msStatus = status }
                        },
                        cancelled = { msCancelRequested },
                    )
                }
            }
            result.onSuccess { profile ->
                msLoginPending = false
                account = profile
                prefs.edit()
                    .putString("accountType", "msa")
                    .putString("accountName", profile.username)
                    .putString("accountUuid", profile.uuid)
                    .putString("msAccessToken", profile.accessToken)
                    .putString("msRefreshToken", profile.refreshToken)
                    .putLong("msExpiresAt", profile.expiresAt)
                    .apply()
                msStatus = "登录成功"
                msError = null
                addLog("INFO", "Microsoft 正版登录成功：" + profile.username + " (" + profile.uuid + ")")
                notice = "已登录 Microsoft 账户 " + profile.username
            }.onFailure { error ->
                msLoginPending = false
                if (msCancelRequested) {
                    msStatus = "已取消登录"
                    msError = null
                    addLog("WARN", "已取消 Microsoft 登录")
                } else {
                    msError = error.message ?: "Microsoft 登录失败"
                    msStatus = "登录失败"
                    addLog("ERROR", "Microsoft 登录失败：" + msError)
                }
            }
            msCancelRequested = false
        }
    }

    fun cancelMicrosoftLogin() {
        if (!msLoginPending) return
        msCancelRequested = true
        msJob?.cancel()
    }

    fun logout() {
        account = null
        msLoginPending = false
        msCancelRequested = true
        prefs.edit()
            .remove("accountType")
            .remove("offlineName")
            .remove("accountName")
            .remove("accountUuid")
            .remove("msAccessToken")
            .remove("msRefreshToken")
            .remove("msExpiresAt")
            .apply()
        addLog("INFO", "已退出账户并清除本地登录凭据")
        notice = "已退出账户"
    }

    fun acceptAgreement() {
        prefs.edit().putBoolean("gplAccepted", true).apply()
        showAgreement = false
        addLog("INFO", "已确认 GPLv3 许可与使用须知")
    }

    fun installVersion(version: MinecraftVersion) {
        if (installRunning) {
            notice = "已有安装任务正在进行，请等待完成或先取消"
            return
        }
        if (version.url.isBlank()) {
            notice = "该版本缺少版本信息地址，无法安装"
            return
        }
        installRunning = true
        installVersionId = version.id
        installStage = "准备安装"
        installDetail = version.id
        installProgress = 0
        installCancelRequested = false
        addLog("INFO", "开始安装版本：" + version.id)
        installJob = viewModelScope.launch {
            val result = runCatching {
                withContext(Dispatchers.IO) {
                    installer.install(
                        versionId = version.id,
                        versionUrl = version.url,
                        onProgress = { stage, percent, detail ->
                            // 下载线程不能直接改 Compose 状态，统一切回主线程。
                            viewModelScope.launch(Dispatchers.Main.immediate) {
                                installStage = stage
                                installProgress = percent
                                installDetail = detail
                            }
                        },
                        cancelled = { installCancelRequested },
                    )
                }
            }
            result.onSuccess { summary ->
                installRunning = false
                installProgress = 100
                installStage = "安装完成"
                selectedVersionId = version.id
                refreshInstalled()
                addLog("INFO", "版本 " + summary.versionId + " 安装完成，共下载/校验 " + summary.files + " 个文件")
                notice = "版本 " + summary.versionId + " 安装完成"
            }.onFailure { error ->
                installRunning = false
                if (installCancelRequested) {
                    installStage = "已取消"
                    addLog("WARN", "已取消安装：" + version.id)
                    notice = "已取消安装 " + version.id
                } else {
                    installStage = "安装失败"
                    installDetail = error.message ?: "未知错误"
                    addLog("ERROR", "安装 " + version.id + " 失败：" + installDetail)
                    notice = "安装失败：" + installDetail
                }
            }
            installCancelRequested = false
        }
    }

    fun cancelInstall() {
        if (!installRunning) return
        installCancelRequested = true
        addLog("WARN", "正在取消安装 " + (installVersionId ?: ""))
        installJob?.cancel()
    }

    fun openContentPicker(item: ContentItem, keepHistory: Boolean = false) {
        if (contentInstallRunning) {
            notice = "内容安装正在进行，请等待完成"
            return
        }
        if (!keepHistory) pickerBackStack = emptyList()
        pickerCanGoBack = pickerBackStack.isNotEmpty()
        pickerItem = item
        pickerVersions = emptyList()
        pickerVersionsError = null
        pickerSelectedVersionId = null
        pickerDependencies = emptyList()
        pickerDepsLoading = false
        pickerVersionsLoading = true
        val request = ++pickerRequest
        ++dependencyRequest
        viewModelScope.launch {
            val result = runCatching { withContext(Dispatchers.IO) { service.fetchContentVersions(item.projectId) } }
            if (request != pickerRequest) return@launch
            pickerVersionsLoading = false
            result.onSuccess { versions ->
                pickerVersions = versions
                if (versions.isEmpty()) {
                    pickerVersionsError = "这个项目没有可安装的版本"
                } else {
                    selectContentVersion(versions.first())
                }
            }.onFailure { error ->
                pickerVersionsError = error.message ?: "获取版本列表失败"
                addLog("ERROR", "获取内容版本失败：" + pickerVersionsError)
            }
        }
    }

    fun closeContentPicker() {
        if (contentInstallRunning) {
            notice = "安装进行中，请先取消或等待完成"
            return
        }
        pickerItem = null
        pickerBackStack = emptyList()
        pickerCanGoBack = false
        pickerVersions = emptyList()
        pickerDependencies = emptyList()
        pickerSelectedVersionId = null
        pickerVersionsLoading = false
        pickerDepsLoading = false
        ++pickerRequest
        ++dependencyRequest
    }

    fun selectContentVersion(version: ContentVersion) {
        pickerSelectedVersionId = version.id
        pickerDependencies = emptyList()
        val item = pickerItem ?: return
        if (item.projectType != "mod") {
            pickerDepsLoading = false
            return
        }
        val request = ++dependencyRequest
        pickerDepsLoading = true
        viewModelScope.launch {
            val enriched = runCatching {
                withContext(Dispatchers.IO) {
                    version.dependencies.map { dep ->
                        if ((dep.dependencyType == "required" || dep.dependencyType == "optional") && dep.projectId.isNotEmpty()) {
                            val (slug, title) = runCatching { service.fetchProjectSlugTitle(dep.projectId) }.getOrDefault("" to "")
                            val withInfo = dep.copy(projectSlug = slug.ifEmpty { dep.projectSlug }, projectName = title.ifEmpty { dep.projectName })
                            if (dep.dependencyType == "required") withInfo.copy(installed = contentManager.isDependencySatisfied(withInfo)) else withInfo
                        } else dep
                    }
                }
            }
            if (request != dependencyRequest || pickerSelectedVersionId != version.id) return@launch
            pickerDepsLoading = false
            enriched.onSuccess { pickerDependencies = it }
                .onFailure { error -> addLog("WARN", "检查前置模组失败：" + (error.message ?: "未知错误")) }
        }
    }

    fun jumpToDependency(dep: ContentDependency) {
        if (dep.projectId.isEmpty()) {
            notice = "这个依赖只给出了内部版本 ID，无法跳转到项目页"
            return
        }
        val current = pickerItem ?: return
        val target = ContentItem(
            projectId = dep.projectId,
            slug = dep.projectSlug,
            title = dep.projectName.ifBlank { dep.projectSlug.ifBlank { dep.projectId } },
            description = "必需前置模组",
            author = "",
            iconUrl = "",
            downloads = 0,
            projectType = "mod",
        )
        pickerBackStack = pickerBackStack + current
        openContentPicker(target, keepHistory = true)
    }

    fun backContentPicker() {
        if (pickerBackStack.isEmpty()) return
        val parent = pickerBackStack.last()
        pickerBackStack = pickerBackStack.dropLast(1)
        openContentPicker(parent, keepHistory = true)
    }

    fun installSelectedContent() {
        if (contentInstallRunning) return
        val item = pickerItem ?: return
        val version = pickerVersions.firstOrNull { it.id == pickerSelectedVersionId }
        if (version == null) {
            notice = "请先选择一个版本"
            return
        }
        if (pickerDepsLoading) {
            notice = "正在检查必需前置，请稍候"
            return
        }
        val missing = pickerDependencies.any { it.dependencyType == "required" && !it.installed }
        if (missing) {
            notice = "请先安装缺少的必需前置模组"
            return
        }
        contentInstallRunning = true
        contentInstallProgress = 0
        contentInstallStage = "准备安装"
        contentInstallDetail = item.title
        contentInstallCancelRequested = false
        addLog("INFO", "开始安装内容：" + item.title + " · " + version.versionNumber)
        contentInstallJob = viewModelScope.launch {
            val result = runCatching {
                withContext(Dispatchers.IO) {
                    val progressCallback: (Int, String) -> Unit = { percent, detail ->
                        viewModelScope.launch(Dispatchers.Main.immediate) {
                            contentInstallProgress = percent
                            contentInstallStage = if (percent >= 100) "安装完成" else if (item.projectType == "modpack") "安装整合包" else "下载内容"
                            contentInstallDetail = detail
                        }
                    }
                    if (item.projectType == "modpack") {
                        contentManager.installModpack(version, progressCallback) { contentInstallCancelRequested }
                    } else {
                        contentManager.install(version, item.projectType, progressCallback) { contentInstallCancelRequested }
                    }
                }
            }
            result.onSuccess { file ->
                contentInstallRunning = false
                contentInstallProgress = 100
                contentInstallStage = "安装完成"
                contentInstallDetail = file.name
                refreshInstalledContent()
                if (item.projectType == "modpack") {
                    addLog("INFO", "整合包已安装：" + item.title + " -> " + file.absolutePath)
                    notice = "整合包 " + item.title + " 已安装"
                } else {
                    addLog("INFO", "已安装内容：" + item.title + " -> " + file.name)
                    notice = "已安装 " + item.title
                }
                val parent = pickerBackStack.lastOrNull()
                if (parent != null) {
                    pickerBackStack = pickerBackStack.dropLast(1)
                    openContentPicker(parent, keepHistory = true)
                } else {
                    pickerItem = null
                    pickerBackStack = emptyList()
                    pickerCanGoBack = false
                    pickerVersions = emptyList()
                    pickerDependencies = emptyList()
                    pickerSelectedVersionId = null
                    ++pickerRequest
                    ++dependencyRequest
                }
            }.onFailure { error ->
                contentInstallRunning = false
                if (contentInstallCancelRequested) {
                    contentInstallStage = "已取消"
                    addLog("WARN", "已取消安装内容：" + item.title)
                    notice = "已取消安装 " + item.title
                } else {
                    contentInstallStage = "安装失败"
                    contentInstallDetail = error.message ?: "未知错误"
                    addLog("ERROR", "安装内容失败：" + contentInstallDetail)
                    notice = "安装失败：" + contentInstallDetail
                }
            }
            contentInstallCancelRequested = false
        }
    }

    fun cancelContentInstall() {
        if (!contentInstallRunning) return
        contentInstallCancelRequested = true
        contentInstallJob?.cancel()
        addLog("WARN", "正在取消内容安装")
    }

    fun installLoader(loader: String, mcVersion: String) {
        if (loaderInstallRunning || installRunning || contentInstallRunning) {
            notice = "已有安装任务正在进行，请等待完成或先取消"
            return
        }
        if (mcVersion.isBlank()) {
            notice = "请先选择一个 Minecraft 版本"
            return
        }
        if (mcVersion !in installedVersions) {
            notice = "请先安装 Minecraft " + mcVersion + " 原版，再安装加载器"
            return
        }
        if (loader != "fabric" && loader != "quilt") {
            notice = "当前 Android 端暂只支持 Fabric / Quilt 加载器"
            return
        }
        loaderInstallRunning = true
        loaderInstallVersionId = mcVersion
        loaderInstallStage = "准备安装加载器"
        loaderInstallDetail = mcVersion
        loaderInstallProgress = 0
        loaderInstallCancelRequested = false
        addLog("INFO", "开始为 " + mcVersion + " 安装 " + loader + " 加载器")
        loaderInstallJob = viewModelScope.launch {
            val result = runCatching {
                withContext(Dispatchers.IO) {
                    loaderInstaller.install(
                        loader = loader,
                        mcVersion = mcVersion,
                        onProgress = { percent, detail ->
                            viewModelScope.launch(Dispatchers.Main.immediate) {
                                loaderInstallProgress = percent
                                loaderInstallDetail = detail
                                loaderInstallStage = if (percent >= 100) "安装完成" else if (percent < 10) "获取加载器信息" else "下载加载器依赖"
                            }
                        },
                        cancelled = { loaderInstallCancelRequested },
                    )
                }
            }
            result.onSuccess { summary ->
                loaderInstallRunning = false
                loaderInstallProgress = 100
                loaderInstallStage = "安装完成"
                refreshInstalled()
                selectedVersionId = summary.instanceId
                val label = summary.loader.replaceFirstChar { it.uppercase() } + " " + summary.loaderVersion
                addLog("INFO", label + " 安装完成：实例 " + summary.instanceId + "，依赖库 " + summary.libraryCount + " 个")
                notice = label + " 已安装"
            }.onFailure { error ->
                loaderInstallRunning = false
                if (loaderInstallCancelRequested) {
                    loaderInstallStage = "已取消"
                    addLog("WARN", "已取消安装 " + loader + " 加载器")
                    notice = "已取消安装加载器"
                } else {
                    loaderInstallStage = "安装失败"
                    loaderInstallDetail = error.message ?: "未知错误"
                    addLog("ERROR", "安装 " + loader + " 加载器失败：" + loaderInstallDetail)
                    notice = "加载器安装失败：" + loaderInstallDetail
                }
            }
            loaderInstallCancelRequested = false
        }
    }

    fun cancelLoaderInstall() {
        if (!loaderInstallRunning) return
        loaderInstallCancelRequested = true
        loaderInstallJob?.cancel()
        addLog("WARN", "正在取消加载器安装")
    }

    fun installRuntime(version: Int) {
        if (runtimeInstallRunning) {
            notice = "运行时正在安装，请等待完成或先取消"
            return
        }
        if (version !in listOf(8, 17, 21, 25)) {
            notice = "当前 APK 未内置 JRE " + version + " 资产"
            return
        }
        runtimeInstallRunning = true
        runtimeInstallVersion = version
        runtimeInstallStage = "准备解压运行时"
        runtimeInstallDetail = "JRE " + version
        runtimeInstallProgress = 0
        runtimeInstallCancelRequested = false
        addLog("INFO", "开始安装 Android Java 运行时：JRE " + version)
        runtimeInstallJob = viewModelScope.launch {
            val result = runCatching {
                withContext(Dispatchers.IO) {
                    runtimeManager.ensureRuntime(
                        version = version,
                        onProgress = { stage, percent, detail ->
                            viewModelScope.launch(Dispatchers.Main.immediate) {
                                runtimeInstallStage = stage
                                runtimeInstallProgress = percent
                                runtimeInstallDetail = detail
                            }
                        },
                        cancelled = { runtimeInstallCancelRequested },
                    )
                }
            }
            result.onSuccess { home ->
                runtimeInstallRunning = false
                runtimeInstallProgress = 100
                runtimeInstallStage = "运行时已就绪"
                installedRuntimes = runtimeManager.installedVersions()
                addLog("INFO", "JRE " + version + " 解压完成：" + home.absolutePath)
                notice = "JRE " + version + " 安装完成"
            }.onFailure { error ->
                runtimeInstallRunning = false
                if (runtimeInstallCancelRequested) {
                    runtimeInstallStage = "已取消"
                    addLog("WARN", "已取消解压 JRE " + version)
                    notice = "已取消安装运行时"
                } else {
                    runtimeInstallStage = "安装失败"
                    runtimeInstallDetail = error.message ?: "未知错误"
                    addLog("ERROR", "解压 JRE " + version + " 失败：" + runtimeInstallDetail)
                    notice = "运行时安装失败：" + runtimeInstallDetail
                }
            }
            runtimeInstallCancelRequested = false
        }
    }

    fun cancelRuntimeInstall() {
        if (!runtimeInstallRunning) return
        runtimeInstallCancelRequested = true
        runtimeInstallJob?.cancel()
        addLog("WARN", "正在取消运行时安装")
    }

    fun launchSelected() {
        val version = selectedVersionId
        if (version.isNullOrBlank()) {
            notice = "请先选择一个版本"
            return
        }
        if (version !in installedVersions) {
            notice = "版本 " + version + " 尚未安装；Android 安装器正在移植中"
            addLog("WARN", "尝试启动未安装版本：" + version)
            return
        }
        val profile = account
        if (profile == null) {
            notice = "请先登录账户（离线账户或 Microsoft 正版账户）再启动游戏"
            return
        }
        addLog("INFO", "正在生成启动计划：" + version)
        viewModelScope.launch {
            val result = runCatching {
                withContext(Dispatchers.IO) {
                    LaunchPlanner(File(storagePath)).build(version, profile)
                }
            }
            result.onSuccess { plan ->
                lastLaunchPlan = plan
                addLog("INFO", "启动计划已生成：主类 " + plan.mainClass + "，JVM 参数 " + plan.jvmArgs.size + " 项，游戏参数 " + plan.gameArgs.size + " 项，需要 Java " + plan.javaMajorVersion)
                plan.warnings.forEach { addLog("WARN", it) }
                if (!runtimeManager.isInstalled(plan.javaMajorVersion)) {
                    notice = "请先在「设置」中安装 JRE " + plan.javaMajorVersion + " 运行时"
                    addLog("WARN", "启动已阻止：缺少 Android Java " + plan.javaMajorVersion + " 运行时")
                } else {
                    addLog("INFO", "Android 运行层已就绪，正在打开游戏窗口：" + version)
                    notice = "正在启动 " + version + "…"
                    val intent = Intent(getApplication(), com.voxel.launcher.GameActivity::class.java)
                        .putExtra("versionId", version)
                        .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                    getApplication<Application>().startActivity(intent)
                }
            }.onFailure { error ->
                val message = error.message ?: "未知错误"
                addLog("ERROR", "启动计划生成失败：" + message)
                notice = "启动计划生成失败：" + message
            }
        }
    }

    fun consumeNotice() {
        notice = null
    }

    fun addLog(level: String, message: String) {
        val row = LogRow(timeFormat.format(Date()), level, message)
        logs = (listOf(row) + logs).take(300)
    }

    fun clearLogs() {
        logs = emptyList()
    }

    companion object {
        const val PAGE_SIZE = 20
    }
}
