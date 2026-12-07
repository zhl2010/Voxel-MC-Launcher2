// 子进程：启动游戏 JVM 并捕获 stdout/stderr。
//
// 只覆盖启动器实际用到的形态：一个可执行文件 + 参数 + 工作目录，
// stdout/stderr 合并成一条管道。不像 posix_spawn 那样提供完整控制。
#pragma once

#include <string>
#include <vector>

#include "platform/os.h"

namespace voxel::platform {

struct ChildProcess {
    ProcessHandle process = kInvalidProcess;
    void* output = nullptr;  // Windows: 管道读端 HANDLE；POSIX: 文件描述符
    int pid = 0;
};

// 启动进程。args 不含可执行文件名本身。
bool SpawnCaptured(const std::wstring& exe, const std::vector<std::wstring>& args,
                   const std::wstring& cwd, ChildProcess* out, std::wstring* error);

// 阻塞读取。返回 >0 字节数，0 表示 EOF，-1 表示错误。
int ReadCaptured(void* output, char* buffer, int size);

// 等待进程退出，最多 timeoutMs。timedOut 为 true 表示超时仍在运行。
bool WaitProcess(ProcessHandle process, int timeoutMs, int* exitCode, bool* timedOut);

// 强制结束进程（POSIX 下向整个进程组发信号）。
void TerminateProcessHandle(ProcessHandle process);

// 关闭管道与进程句柄；不负责等待退出。
void CloseProcess(ChildProcess& child);

}  // namespace voxel::platform
