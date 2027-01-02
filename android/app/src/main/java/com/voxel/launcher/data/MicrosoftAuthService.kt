package com.voxel.launcher.data

import org.json.JSONObject
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder

/** Microsoft 设备码登录 → Xbox Live → XSTS → Minecraft 服务令牌 → 正版档案。 */
class MicrosoftAuthService {
    data class DeviceCode(
        val deviceCode: String,
        val userCode: String,
        val verificationUri: String,
        val message: String,
        val expiresIn: Int,
        val interval: Int,
    )

    // 与 Windows 原生版一致：使用已注册 Android/桌面社区回调的 FCL 公共客户端。
    private val clientId = "d903cc0e-c3b4-4a3c-b347-06c2e6269be0"
    private val scope = "XboxLive.signin offline_access"
    private val deviceCodeUrl = "https://login.microsoftonline.com/consumers/oauth2/v2.0/devicecode"
    private val tokenUrl = "https://login.microsoftonline.com/consumers/oauth2/v2.0/token"
    private val xblUrl = "https://user.auth.xboxlive.com/user/authenticate"
    private val xstsUrl = "https://xsts.auth.xboxlive.com/xsts/authorize"
    private val mcLoginUrl = "https://api.minecraftservices.com/authentication/login_with_xbox"
    private val mcProfileUrl = "https://api.minecraftservices.com/minecraft/profile"

    private fun encode(value: String): String = URLEncoder.encode(value, "UTF-8")

    private data class Response(val status: Int, val body: String)

    private fun request(
        url: String,
        method: String,
        contentType: String? = null,
        body: String? = null,
        bearer: String? = null,
    ): Response {
        val connection = (URL(url).openConnection() as HttpURLConnection).apply {
            requestMethod = method
            connectTimeout = 15_000
            readTimeout = 25_000
            setRequestProperty("Accept", "application/json")
            setRequestProperty("User-Agent", "VoxelLauncher-Android/2.6.1 (GPL-3.0-or-later)")
            if (bearer != null) setRequestProperty("Authorization", "Bearer " + bearer)
            if (contentType != null) setRequestProperty("Content-Type", contentType)
            if (body != null) {
                doOutput = true
                outputStream.use { it.write(body.toByteArray(Charsets.UTF_8)) }
            }
        }
        try {
            val code = connection.responseCode
            val stream = if (code in 200..299) connection.inputStream else connection.errorStream
            val text = stream?.bufferedReader(Charsets.UTF_8)?.use { it.readText() }.orEmpty()
            return Response(code, text)
        } finally {
            connection.disconnect()
        }
    }

    private fun postJson(url: String, json: JSONObject, bearer: String? = null): Response =
        request(url, "POST", "application/json", json.toString(), bearer)

    private fun parseError(resp: Response, fallback: String): String {
        val json = runCatching { JSONObject(resp.body) }.getOrNull()
        val desc = json?.optString("error_description").orEmpty().ifEmpty { json?.optString("error").orEmpty() }
        val detail = json?.optJSONObject("error")?.optString("message").orEmpty()
        val message = when {
            desc.isNotEmpty() -> desc
            detail.isNotEmpty() -> detail
            else -> resp.body.take(300)
        }
        return fallback + "（HTTP " + resp.status + "）" + if (message.isBlank()) "" else "：" + message
    }

    fun startDeviceCode(emailHint: String): DeviceCode {
        var form = "client_id=" + encode(clientId) + "&scope=" + encode(scope)
        if (emailHint.isNotBlank()) form += "&login_hint=" + encode(emailHint.trim())
        val resp = request(deviceCodeUrl, "POST", "application/x-www-form-urlencoded", form)
        if (resp.status !in 200..299) throw IOException(parseError(resp, "申请设备码失败"))
        val root = JSONObject(resp.body)
        val code = DeviceCode(
            deviceCode = root.optString("device_code"),
            userCode = root.optString("user_code"),
            verificationUri = root.optString("verification_uri", root.optString("verification_url")),
            message = root.optString("message"),
            expiresIn = root.optInt("expires_in", 900),
            interval = root.optInt("interval", 5),
        )
        if (code.deviceCode.isEmpty() || code.userCode.isEmpty() || code.verificationUri.isEmpty()) {
            throw IOException("设备码响应缺少必要字段")
        }
        return code
    }

    private fun pollToken(code: DeviceCode, onStatus: (String) -> Unit, cancelled: () -> Boolean): JSONObject {
        val form = "grant_type=urn:ietf:params:oauth:grant-type:device_code&client_id=" + encode(clientId) +
            "&device_code=" + encode(code.deviceCode)
        val deadline = System.currentTimeMillis() + maxOf(60, code.expiresIn) * 1000L
        var interval = code.interval.coerceAtLeast(1)
        while (System.currentTimeMillis() < deadline) {
            if (cancelled()) throw IOException("已取消登录")
            Thread.sleep(interval * 1000L)
            if (cancelled()) throw IOException("已取消登录")
            val resp = request(tokenUrl, "POST", "application/x-www-form-urlencoded", form)
            if (resp.status in 200..299) return JSONObject(resp.body)
            val err = runCatching { JSONObject(resp.body).optString("error") }.getOrDefault("")
            if (err == "authorization_pending") {
                onStatus("等待在浏览器中完成 Microsoft 授权…")
                continue
            }
            if (err == "slow_down") {
                interval += 5
                onStatus("等待授权中（微软要求降低轮询频率）…")
                continue
            }
            throw IOException(parseError(resp, "获取 Microsoft 令牌失败"))
        }
        throw IOException("授权超时，请重新尝试")
    }

    fun completeLogin(
        code: DeviceCode,
        onStatus: (String) -> Unit,
        cancelled: () -> Boolean,
    ): AccountProfile {
        val tokenDoc = pollToken(code, onStatus, cancelled)
        val msAccess = tokenDoc.optString("access_token")
        if (msAccess.isEmpty()) throw IOException("未取到 Microsoft 访问令牌")
        val refreshToken = tokenDoc.optString("refresh_token")

        if (cancelled()) throw IOException("已取消登录")
        onStatus("正在验证 Xbox Live…")
        val xblBody = JSONObject()
            .put("Properties", JSONObject()
                .put("AuthMethod", "RPS")
                .put("SiteName", "user.auth.xboxlive.com")
                .put("RpsTicket", "d=" + msAccess))
            .put("RelyingParty", "http://auth.xboxlive.com")
            .put("TokenType", "JWT")
        val xblResp = postJson(xblUrl, xblBody)
        if (xblResp.status !in 200..299) throw IOException(parseError(xblResp, "Xbox Live 验证失败"))
        val xblDoc = JSONObject(xblResp.body)
        val xblToken = xblDoc.optString("Token")
        val xui = xblDoc.optJSONObject("DisplayClaims")?.optJSONArray("xui")
        val uhs = if (xui != null && xui.length() > 0) xui.optJSONObject(0)?.optString("uhs").orEmpty() else ""
        if (xblToken.isEmpty() || uhs.isEmpty()) throw IOException("Xbox Live 响应缺少令牌")

        if (cancelled()) throw IOException("已取消登录")
        onStatus("正在换取 XSTS 令牌…")
        val xstsBody = JSONObject()
            .put("Properties", JSONObject()
                .put("SandboxId", "RETAIL")
                .put("UserTokens", org.json.JSONArray().put(xblToken)))
            .put("RelyingParty", "rp://api.minecraftservices.com/")
            .put("TokenType", "JWT")
        val xstsResp = postJson(xstsUrl, xstsBody)
        if (xstsResp.status !in 200..299) throw IOException(parseError(xstsResp, "XSTS 验证失败"))
        val xstsToken = JSONObject(xstsResp.body).optString("Token")
        if (xstsToken.isEmpty()) throw IOException("XSTS 响应缺少令牌")

        if (cancelled()) throw IOException("已取消登录")
        onStatus("正在登录 Minecraft…")
        val mcBody = JSONObject().put("identityToken", "XBL3.0 x=" + uhs + ";" + xstsToken)
        val mcResp = postJson(mcLoginUrl, mcBody)
        if (mcResp.status !in 200..299) throw IOException(parseError(mcResp, "Minecraft 登录失败"))
        val mcDoc = JSONObject(mcResp.body)
        val mcToken = mcDoc.optString("access_token")
        if (mcToken.isEmpty()) throw IOException("未取到 Minecraft 访问令牌")
        val expiresIn = mcDoc.optLong("expires_in", 43200L)

        if (cancelled()) throw IOException("已取消登录")
        onStatus("正在读取玩家档案…")
        val profileResp = request(mcProfileUrl, "GET", bearer = mcToken)
        if (profileResp.status == 404) throw IOException("该账号没有 Minecraft 正版档案（需先在 minecraft.net 购买）")
        if (profileResp.status !in 200..299) throw IOException(parseError(profileResp, "读取玩家档案失败"))
        val profile = JSONObject(profileResp.body)
        val name = profile.optString("name")
        val rawId = profile.optString("id")
        val uuid = if (rawId.length == 32) {
            rawId.substring(0, 8) + "-" + rawId.substring(8, 12) + "-" + rawId.substring(12, 16) + "-" +
                rawId.substring(16, 20) + "-" + rawId.substring(20)
        } else rawId
        if (name.isEmpty() || uuid.isEmpty()) throw IOException("该账号没有 Minecraft 正版档案")
        return AccountProfile(
            username = name,
            uuid = uuid,
            type = "msa",
            accessToken = mcToken,
            refreshToken = refreshToken,
            expiresAt = System.currentTimeMillis() / 1000L + expiresIn,
        )
    }

    /** 外置登录（Yggdrasil / LittleSkin 等兼容认证服务器）。密码只发送到用户填写的 HTTPS 认证服务器。 */
    fun yggdrasilLogin(serverUrl: String, username: String, password: String): AccountProfile {
        if (username.isBlank() || password.isEmpty()) throw IOException("请填写外置账户的邮箱/用户名和密码")
        var base = serverUrl.trim().trimEnd('/')
        if (base.isEmpty()) base = "https://littleskin.cn/api/yggdrasil"
        if (!base.contains("://")) base = "https://" + base
        if (!base.contains("/authserver")) {
            if (!base.contains("/api/yggdrasil")) base += "/api/yggdrasil"
        }
        if (base.startsWith("http://")) {
            val hostPort = base.removePrefix("http://").substringBefore('/')
            val host = hostPort.substringBefore(':')
            val local = host == "localhost" || host == "127.0.0.1" || host == "[::1]"
            if (!local) throw IOException("该认证服务器使用 HTTP，密码会明文传输，已拒绝登录；请改用 https:// 地址")
        }
        val body = JSONObject()
            .put("agent", JSONObject().put("name", "Minecraft").put("version", 1))
            .put("username", username.trim())
            .put("password", password)
            .put("requestUser", false)
        val resp = postJson(base + "/authserver/authenticate", body)
        if (resp.status !in 200..299) throw IOException(parseError(resp, "外置登录失败"))
        val doc = JSONObject(resp.body)
        val token = doc.optString("accessToken")
        if (token.isEmpty()) throw IOException("认证服务器未返回 accessToken")
        val profile = doc.optJSONObject("selectedProfile")
        var name = profile?.optString("name").orEmpty()
        val rawId = profile?.optString("id").orEmpty()
        var uuid = if (rawId.length == 32) {
            rawId.substring(0, 8) + "-" + rawId.substring(8, 12) + "-" + rawId.substring(12, 16) + "-" +
                rawId.substring(16, 20) + "-" + rawId.substring(20)
        } else rawId
        if (name.isEmpty() || uuid.isEmpty()) {
            name = username.trim()
            uuid = java.util.UUID.nameUUIDFromBytes(("OfflinePlayer:" + name).toByteArray(Charsets.UTF_8)).toString()
        }
        return AccountProfile(name, uuid, "yggdrasil", accessToken = token, server = base)
    }
}
