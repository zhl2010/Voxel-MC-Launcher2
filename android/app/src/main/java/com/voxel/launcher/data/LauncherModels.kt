package com.voxel.launcher.data

enum class AppPage(val label: String, val eyebrow: String) {
    Home("首页", "HOME"),
    Versions("下载", "VERSIONS"),
    Account("账户", "ACCOUNT"),
    Settings("设置", "SETTINGS"),
    Logs("日志", "LOGS"),
}

enum class ContentType(val key: String, val label: String) {
    Mod("mod", "模组"),
    ResourcePack("resourcepack", "资源包"),
    Shader("shader", "光影包"),
    Modpack("modpack", "整合包"),
}

data class MinecraftVersion(
    val id: String,
    val type: String,
    val url: String,
    val releaseTime: String,
)

data class ManifestData(
    val latestRelease: String,
    val latestSnapshot: String,
    val versions: List<MinecraftVersion>,
)

data class ContentItem(
    val projectId: String,
    val slug: String,
    val title: String,
    val description: String,
    val author: String,
    val iconUrl: String,
    val downloads: Long,
    val projectType: String,
)

data class ContentResult(
    val total: Int,
    val items: List<ContentItem>,
)

data class ContentFile(
    val url: String,
    val fileName: String,
    val size: Long,
    val sha1: String,
    val primary: Boolean,
)

data class ContentDependency(
    val projectId: String,
    val versionId: String,
    val dependencyType: String,
    val projectName: String = "",
    val projectSlug: String = "",
    val installed: Boolean = false,
)

data class ContentVersion(
    val id: String,
    val projectId: String,
    val name: String,
    val versionNumber: String,
    val versionType: String,
    val gameVersions: List<String>,
    val loaders: List<String>,
    val files: List<ContentFile>,
    val dependencies: List<ContentDependency>,
)

data class InstalledContent(
    val name: String,
    val path: String,
    val size: Long,
    val enabled: Boolean,
)

data class InstalledModpack(
    val folder: String,
    val name: String,
    val versionId: String,
    val minecraftVersion: String,
    val loaderSummary: String,
    val fileCount: Int,
    val path: String,
)

data class OfflineAccount(
    val username: String,
    val uuid: String,
)

data class AccountProfile(
    val username: String,
    val uuid: String,
    val type: String,
    val accessToken: String = "",
    val refreshToken: String = "",
    val expiresAt: Long = 0,
    val server: String = "",
)

data class TaskRow(
    val id: String,
    val name: String,
    val detail: String,
    val progress: Float,
    val finished: Boolean = false,
    val failed: Boolean = false,
)

data class LogRow(
    val time: String,
    val level: String,
    val message: String,
)
