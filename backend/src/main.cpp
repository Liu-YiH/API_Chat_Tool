#include "ws_server.hpp"
#include "llm_client.hpp"

#include <boost/asio/io_context.hpp>
#include <iostream>
#include <cstdlib>  // std::getenv

#include <windows.h>

int main() {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    // ── 读取 API Key ────────────────────────────────────
    // 从环境变量读取，避免硬编码在代码里（安全实践）
    // 启动前需要设置：
    //   Windows PowerShell: $env:DEEPSEEK_API_KEY = "sk-..."
    //   Linux bash:         export DEEPSEEK_API_KEY="sk-..."
    const char* api_key_env = std::getenv("DEEPSEEK_API_KEY");
    if (!api_key_env) {
        std::cerr << "[错误] 请设置环境变量 DEEPSEEK_API_KEY\n";
        return 1;
    }
    std::string api_key(api_key_env);

    // ── 初始化核心对象 ───────────────────────────────────
    // io_context 是 Boost.Asio 的核心，负责管理所有 I/O 事件
    // 可以把它理解为一个"事件调度器"
    boost::asio::io_context ioc;

    LLMClient           llm_client(api_key);
    ConversationManager conversation_manager(llm_client, /*max_turns=*/10, 4);
    WsServer            server(ioc, 9000, conversation_manager);

    server.start();  // 开始监听，此函数内部是死循环，不会返回

    return 0;
}