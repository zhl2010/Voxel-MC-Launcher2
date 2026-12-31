// HTTP 客户端：Windows 用 WinHTTP，Linux/macOS 用 libcurl；镜像路由两平台共用。
//
// 设计取舍：
//  1. 不引 libcurl：WinHTTP 是系统组件，TLS/代理/重定向都是现成的，省一个二进制依赖。
//  2. 镜像策略复刻旧 Electron 版 network.js：piston-meta 的 JSON 文档优先官方
//     （BMCLAPI 的清单端点会多跳一次且常更慢），大文件/资源/库优先镜像，失败再回落官方。
//  3. 每个候选主机最多试 2 次，最终失败把最后一条 HTTP 错误抛给上层，UI 能显示具体原因。
#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace voxel::net {

// 与 network.js 的 mirrorUrl() 一一对应
std::vector<std::wstring> Candidates(const std::wstring& url, const nlohmann::json& settings);

// 取 JSON / 小文本：先试候选列表，成功返回 2xx 的 body
bool GetText(const std::wstring& url, const nlohmann::json& settings, std::string& out,
             std::wstring* error);

// 带自定义请求头的 JSON GET（不做镜像/重试）：CurseForge 官方 API 需要 x-api-key 请求头。
// headers 中的值不会写入日志。
bool GetTextWithHeaders(const std::wstring& url, const nlohmann::json& settings,
                        const std::vector<std::pair<std::string, std::string>>& headers,
                        std::string& out, std::wstring* error);

bool PostTextWithHeaders(const std::wstring& url, const nlohmann::json& settings,
                         const std::vector<std::pair<std::string, std::string>>& headers,
                         const std::string& contentType, const std::string& body, std::string& out,
                         int* status, std::wstring* error);

// 下载到文件：使用本任务独占的临时文件，完成后原子改名；onChunk 报告新增字节数；cancel 可中断。
// 同一目标路径的并发下载会由内部协调器合并：后来的任务等待并复用成功结果；
// reportWaiting=true 时等待开始/结束会分别以 kChunkWaiting/kChunkWaitDone 哨兵通知 onChunk（安装器用于展示等待状态）。
bool GetFile(const std::wstring& url, const std::wstring& dest, const nlohmann::json& settings,
             std::wstring* error, const std::function<void(uint64_t)>& onChunk,
             const std::atomic<bool>* cancel = nullptr, bool reportWaiting = false);

// 分段下载：探测到服务器支持 Range 时把文件切成几段并发拉取，
// 某段连接中断/变慢会从已写入位置续传而不是整份重下；不支持 Range 或文件太小时自动退回 GetFile。
// onChunk 会被多个线程同时调用，调用方需自行保证累计值线程安全。
bool GetFileParallel(const std::wstring& url, const std::wstring& dest,
                     const nlohmann::json& settings, std::wstring* error,
                     const std::function<void(uint64_t)>& onChunk,
                     const std::atomic<bool>* cancel = nullptr, bool reportWaiting = false);

// 单次请求（不带镜像/重试），给需要自己控制候选顺序的场景用
bool GetFileOnce(const std::wstring& url, const std::wstring& dest, const std::string& proxy,
                 std::wstring* error, const std::function<void(uint64_t)>& onChunk,
                 const std::atomic<bool>* cancel);

std::wstring MirrorUrl(const std::wstring& url, const nlohmann::json& settings);

// 单次 POST（无镜像/重试）。返回 true 表示拿到了 HTTP 响应，
// 无论状态码是 2xx 还是 4xx/5xx —— 调用方需要读取 out 里的错误描述。
bool PostText(const std::wstring& url, const nlohmann::json& settings,
              const std::string& contentType, const std::string& body, std::string& out,
              int* status, std::wstring* error);

}  // namespace voxel::net
