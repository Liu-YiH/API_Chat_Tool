#pragma once
#include <boost/beast.hpp>
#include <boost/asio.hpp>
#include <atomic>
#include "conversation_manager.hpp"

namespace beast     = boost::beast;
namespace websocket = beast::websocket;
namespace net       = boost::asio;
using     tcp       = net::ip::tcp;

class Session : public std::enable_shared_from_this<Session> {
public:
    Session(tcp::socket socket, ConversationManager& conversation_manager);
    void start();

private:
    void do_read();
    void do_write(const std::string& message);
    void handle_message(const std::string& raw);

    websocket::stream<tcp::socket> ws_;
    beast::flat_buffer             buffer_;
    ConversationManager&           conversation_manager_;
    std::atomic<bool>              abort_flag_{false};  // ★ 新增
    std::mutex write_mutex_;
};

class WsServer {
public:
    WsServer(net::io_context& ioc, unsigned short port,
             ConversationManager& conversation_manager);
    void start();

private:
    void do_accept();
    net::io_context&     ioc_;
    tcp::acceptor        acceptor_;
    ConversationManager& conversation_manager_;
};