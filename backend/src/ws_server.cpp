#include "ws_server.hpp"
#include <nlohmann/json.hpp>
#include <iostream>
#include <thread>

using json = nlohmann::json;

// ── Session ───────────────────────────────────────────

Session::Session(tcp::socket socket, ConversationManager& conversation_manager)
    : ws_(std::move(socket))
    , conversation_manager_(conversation_manager)
{}

void Session::start() {
    ws_.accept();
    std::cout << "[WS] client connected\n";
    do_read();
}

void Session::do_read() {
    buffer_.consume(buffer_.size());

    beast::error_code ec;
    ws_.read(buffer_, ec);

    if (ec) {
        if (ec != websocket::error::closed) {
            std::cerr << "[WS] read error: " << ec.message() << "\n";
        }
        return;
    }

    std::string message = beast::buffers_to_string(buffer_.data());
    std::cout << "[WS] received: " << message << "\n";

    handle_message(message);
    // 注意：不再在这里无条件调用 do_read()
    // handle_message 内部会在适当时机恢复读取
}

void Session::handle_message(const std::string& raw) {
    json j;
    try {
        j = json::parse(raw);
    } catch (...) {
        do_write(R"({"type":"error","message":"invalid json"})");
        do_read();
        return;
    }

    std::string type = j.value("type", "");

    if (type == "chat") {
        std::string user_message = j.value("message", "");
        if (user_message.empty()) { do_read(); return; }

        abort_flag_.store(false);

        // ★ 关键修复：把阻塞的 chat() 放到独立线程
        //   当前线程立即 do_read()，这样 abort 消息才能被接收
        std::thread([this,
                     self = shared_from_this(),
                     user_message = std::move(user_message)]() mutable
        {
            conversation_manager_.chat(
                user_message,
                [this, self](const Delta& delta) {
                    switch (delta.type) {
                        case DeltaType::Invalid:
                            do_write((json{{"type","error"},{"message",delta.text}}).dump());
                            break;
                        case DeltaType::Done: {
                            do_write(R"({"type":"done"})");
                            json mu;
                            mu["type"]       = "summary_updated";
                            mu["summary"]    = conversation_manager_.get_summary();
                            json st          = json::array();
                            for (const auto& msg : conversation_manager_.get_short_term())
                                st.push_back({{"role", msg.role}, {"content", msg.content}});
                            mu["short_term"] = st;
                            do_write(mu.dump());
                            break;
                        }
                        case DeltaType::Reasoning:
                            do_write((json{{"type","reasoning"},{"delta",delta.text}}).dump());
                            break;
                        case DeltaType::Content:
                            do_write((json{{"type","stream"},{"delta",delta.text}}).dump());
                            break;
                        default:
                            std::cerr << "未知 DeltaType\n";
                    }
                },
                abort_flag_
            );
        }).detach();  // detach 让线程独立运行

        do_read();  // ★ 立即恢复读取，abort 消息才能到达
    } else if (type == "abort") {                  // ★ 新增
        abort_flag_.store(true);
        std::cout << "[WS] abort requested\n";
        do_read();

    } else if (type == "new_chat") {
        conversation_manager_.reset();
        do_write(R"({"type":"new_chat_ok"})");
        do_read();

    } else if (type == "restore") {
        std::string summary = j.value("summary", "");
        std::vector<Message> short_term;
        if (j.contains("short_term") && j["short_term"].is_array()) {
            for (const auto& msg : j["short_term"])
                short_term.emplace_back(msg.value("role",""), msg.value("content",""));
        }
        conversation_manager_.restore(summary, short_term);
        do_write(R"({"type":"restore_ok"})");
        do_read();

    } else if (type == "set_system_prompt") {
        conversation_manager_.set_system_prompt(j.value("prompt", ""));
        do_write(R"({"type":"system_prompt_ok"})");
        do_read();

    } else if (type == "set_params") {
        ModelParams p;
        p.temperature       = j.value("temperature",       1.0f);
        p.top_p             = j.value("top_p",             1.0f);
        p.frequency_penalty = j.value("frequency_penalty", 0.0f);
        p.presence_penalty  = j.value("presence_penalty",  0.0f);
        p.max_tokens        = j.value("max_tokens",        4096);
        conversation_manager_.set_params(p);
        do_write(R"({"type":"set_params_ok"})");
        do_read();

    } else {
        do_read();
    }
}

void Session::do_write(const std::string& message) {
    std::lock_guard<std::mutex> lock(write_mutex_);
    beast::error_code ec;
    ws_.text(true);
    ws_.write(net::buffer(message), ec);
    if (ec) {
        std::cerr << "[WS] write error: " << ec.message() << "\n";
    }
}

// ── WsServer ──────────────────────────────────────────

WsServer::WsServer(net::io_context& ioc, unsigned short port, ConversationManager& conversation_manager)
    : ioc_(ioc)
    , acceptor_(ioc, tcp::endpoint(tcp::v4(), port))
    , conversation_manager_(conversation_manager)
{}

void WsServer::start() {
    std::cout << "[WS] server listening on port 9000\n";
    do_accept();
}

void WsServer::do_accept() {
    while (true) {
        tcp::socket socket = acceptor_.accept();
        auto session = std::make_shared<Session>(std::move(socket), conversation_manager_);
        session->start();
    }
}