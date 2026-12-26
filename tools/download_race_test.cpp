// 回归测试：多个线程同时通过 net::GetFile 下载同一目标 / 不同目标。
// 本地回环 HTTP 服务器不依赖外网；验证协调器单飞复用、独立目标可并行、等待状态哨兵。
#include "net/http.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")

namespace {
struct TestServer {
    SOCKET listener = INVALID_SOCKET;
    std::thread worker;
    std::atomic<bool> stop{false};
    std::atomic<int> requests{0};
    std::atomic<int> delayMs{120};
    std::atomic<int> failFirst{0};
    std::string body;

    bool Start() {
        listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listener == INVALID_SOCKET) return false;
        int yes = 1;
        setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) return false;
        int len = sizeof(addr);
        if (getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &len) != 0) return false;
        port = ntohs(addr.sin_port);
        if (listen(listener, SOMAXCONN) != 0) return false;
        worker = std::thread([this]() { Loop(); });
        return true;
    }
    int port = 0;
    void Loop() {
        while (!stop.load()) {
            sockaddr_in peer{};
            int plen = sizeof(peer);
            SOCKET client = accept(listener, reinterpret_cast<sockaddr*>(&peer), &plen);
            if (client == INVALID_SOCKET) { if (stop.load()) break; continue; }
            std::thread([this, client]() { Serve(client); }).detach();
        }
    }
    void Serve(SOCKET client) {
        char buffer[4096];
        std::string header;
        while (header.find("\r\n\r\n") == std::string::npos) {
            int n = recv(client, buffer, sizeof(buffer), 0);
            if (n <= 0) break;
            header.append(buffer, static_cast<size_t>(n));
        }
        const int seq = requests.fetch_add(1) + 1;
        if (seq <= failFirst.load()) {
            // 模拟服务端中途断开/坏响应：不发任何响应直接关连接
            closesocket(client);
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(delayMs.load()));
        std::string response = "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: " +
                               std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n";
        response += body;
        size_t sent = 0;
        while (sent < response.size()) {
            int n = send(client, response.data() + sent, static_cast<int>(response.size() - sent), 0);
            if (n <= 0) break;
            sent += static_cast<size_t>(n);
        }
        shutdown(client, SD_SEND);
        closesocket(client);
    }
    void Finish() {
        stop.store(true);
        if (listener != INVALID_SOCKET) { closesocket(listener); listener = INVALID_SOCKET; }
        if (worker.joinable()) worker.join();
    }
    ~TestServer() { Finish(); }
};

std::string ReadAll(const std::wstring& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

int failures = 0;
void Expect(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failures;
}
}  // namespace

int main() {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { std::printf("WSAStartup failed\n"); return 2; }
    TestServer server;
    server.body.resize(512 * 1024);
    for (size_t i = 0; i < server.body.size(); ++i) server.body[i] = static_cast<char>('A' + (i % 23));
    if (!server.Start()) { std::printf("server start failed\n"); return 2; }
    const std::wstring base = L"http://127.0.0.1:" + std::to_wstring(server.port) + L"/";
    const nlohmann::json settings = nlohmann::json::object();
    const std::wstring dir = std::filesystem::temp_directory_path().wstring() + L"\\voxel-download-race-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    // 1) 8 个线程下同一目标：只应真正发出 1 次下载，其他线程等待并复用成功结果。
    {
        server.requests.store(0);
        server.delayMs.store(150);
        const std::wstring dest = dir + L"\\same.bin";
        std::atomic<int> okCount{0}, waitingSignals{0};
        std::vector<std::thread> threads;
        for (int i = 0; i < 8; ++i) {
            threads.emplace_back([&]() {
                std::wstring error;
                bool ok = voxel::net::GetFile(base + L"same.bin", dest, settings, &error, [&](uint64_t bytes) {
                    if (bytes == UINT64_MAX) waitingSignals.fetch_add(1);
                    else if (bytes == UINT64_MAX - 1) waitingSignals.fetch_sub(1);
                }, nullptr, true);
                if (ok) okCount.fetch_add(1);
                else std::printf("  same-target error: %ls\n", error.c_str());
            });
        }
        for (auto& t : threads) t.join();
        std::string got = ReadAll(dest);
        Expect(okCount.load() == 8, "same target: all 8 callers succeed");
        Expect(okCount.load() == 8 && got == server.body, "same target: file content complete and correct");
        if (server.requests.load() != 1) std::printf("  same-target request count=%d\n", server.requests.load());
        Expect(server.requests.load() == 1, "same target: only one real HTTP download (others reuse)");
        Expect(waitingSignals.load() == 0, "same target: waiting status balanced");
    }

    // 2) 不同目标：互不阻塞，各自发起下载。
    {
        server.requests.store(0);
        server.delayMs.store(100);
        std::atomic<int> okCount{0};
        std::vector<std::thread> threads;
        for (int i = 0; i < 4; ++i) {
            threads.emplace_back([&, i]() {
                std::wstring error;
                bool ok = voxel::net::GetFile(base + L"file" + std::to_wstring(i) + L".bin",
                                              dir + L"\\diff" + std::to_wstring(i) + L".bin", settings,
                                              &error, [](uint64_t) {}, nullptr);
                if (ok) okCount.fetch_add(1);
            });
        }
        for (auto& t : threads) t.join();
        Expect(okCount.load() == 4, "different targets: all succeed");
        Expect(server.requests.load() == 4, "different targets: downloads run independently");
    }

    // 3) 负责人失败后等待者接手：服务端让前 2 次连接直接断开（首个负责人的内部 2 次尝试都失败），
    //    等待者应自动接手重新下载并成功，不会一起失败，也不留下 .part 临时文件。
    {
        server.requests.store(0);
        server.failFirst.store(2);
        server.delayMs.store(60);
        const std::wstring dest = dir + L"\\retry.bin";
        std::atomic<int> okCount{0};
        std::vector<std::thread> threads;
        for (int i = 0; i < 5; ++i) {
            threads.emplace_back([&]() {
                std::wstring error;
                bool ok = voxel::net::GetFile(base + L"retry.bin", dest, settings, &error, [](uint64_t) {}, nullptr);
                if (ok) okCount.fetch_add(1); else std::printf("  retry error: %ls\n", error.c_str());
            });
        }
        for (auto& t : threads) t.join();
        // 首个负责人自己的两次尝试都失败会如实返回失败（上层安装器还会重试它）；其余 4 个等待者接手后成功。
        Expect(okCount.load() == 4, "owner failure: the 4 waiting callers recover via takeover");
        Expect(ReadAll(dest) == server.body, "owner failure: final file complete");
        int leftover = 0;
        for (const auto& entry : std::filesystem::directory_iterator(dir)) {
            if (entry.path().filename().wstring().find(L".part") != std::wstring::npos) ++leftover;
        }
        Expect(leftover == 0, "owner failure: no .part leftovers");
    }
    server.Finish();
    std::filesystem::remove_all(dir);
    WSACleanup();
    std::printf(failures == 0 ? "ALL TESTS PASSED\n" : "TESTS FAILED: %d\n", failures);
    return failures == 0 ? 0 : 1;
}
