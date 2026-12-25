// 命令客户端：原生界面对 Bridge 的最小封装。
//
// 发送 {id, cmd, args}，按 id 回填回调；事件走 SetEventHandler。
// id 一律用字符串，避免同步/异步两条回包路径的数字/字符串类型差异。
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>

#include "app/bridge.h"
#include "nlohmann/json.hpp"

#include "local_transport.h"

namespace voxel::native {

using Json = nlohmann::json;

class Api {
  public:
    using Callback = std::function<void(bool ok, const Json& data, const std::string& error)>;
    using EventHandler = std::function<void(const std::string& name, const Json& payload)>;

    void Init(std::shared_ptr<Bridge> bridge, LocalTransport* transport) {
        bridge_ = std::move(bridge);
        transport_ = transport;
        if (transport_) {
            transport_->SetHandler([this](const Json& message) { OnMessage(message); });
        }
    }

    void Detach() {
        if (transport_) transport_->SetHandler(nullptr);
        pending_.clear();
        eventHandler_ = nullptr;
        bridge_.reset();
        transport_ = nullptr;
    }

    void SetEventHandler(EventHandler handler) { eventHandler_ = std::move(handler); }

    void Call(const std::string& cmd, Json args, Callback callback) {
        if (!bridge_) return;
        const std::string id = std::to_string(++nextId_);
        if (callback) pending_[id] = std::move(callback);
        bridge_->Dispatch(Json{{"id", id}, {"cmd", cmd}, {"args", std::move(args)}});
    }

    void Call(const std::string& cmd, Json args) { Call(cmd, std::move(args), nullptr); }
    void Call(const std::string& cmd) { Call(cmd, Json::object(), nullptr); }

  private:
    void OnMessage(const Json& message) {
        const std::string type = message.value("type", std::string());
        if (type == "event") {
            if (eventHandler_) {
                eventHandler_(message.value("event", std::string()),
                              message.contains("payload") ? message["payload"] : Json::object());
            }
            return;
        }

        std::string id;
        if (message.contains("id")) {
            const Json& raw = message["id"];
            if (raw.is_string()) {
                id = raw.get<std::string>();
            } else if (raw.is_number_integer()) {
                id = std::to_string(raw.get<long long>());
            } else {
                id = raw.dump();
            }
        }
        auto it = pending_.find(id);
        if (it == pending_.end()) return;
        Callback callback = std::move(it->second);
        pending_.erase(it);

        const bool ok = message.value("ok", false);
        Json data = message.contains("data") ? message["data"] : Json();
        std::string error = ok ? std::string() : message.value("error", std::string("操作失败"));
        if (callback) callback(ok, data, error);
    }

    std::shared_ptr<Bridge> bridge_;
    LocalTransport* transport_ = nullptr;
    std::map<std::string, Callback> pending_;
    EventHandler eventHandler_;
    long long nextId_ = 0;
};

}  // namespace voxel::native
