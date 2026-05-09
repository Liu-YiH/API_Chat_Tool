#include "llm_client.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <iostream>
#include <string>
#include <sstream>

using json = nlohmann::json;

// ── userdata 结构体（仅此文件内部使用）─────────────────
struct CurlWriteContext {
    StreamCallback*    callback;
    std::atomic<bool>* abort_flag;   // 可为 nullptr
    bool               done_sent = false;
};

// libcurl 收到数据块时的回调函数
// 改名为 on_curl_data_received，避免与 curl.h 中的 typedef 同名冲突
//
// 参数说明（libcurl 规定的固定签名）：
//   ptr      : 本次收到的数据块指针
//   size     : 固定为 1
//   nmemb    : 本次数据块的字节数
//   userdata : 我们传入的自定义指针，这里是 CurlWriteContext*
// 返回值：必须返回 size * nmemb，否则 libcurl 会中止请求
static size_t on_curl_data_received(char* ptr, size_t size, size_t nmemb, void* userdata) {
    size_t total_bytes = size * nmemb;

    auto* ctx      = static_cast<CurlWriteContext*>(userdata);
    auto* callback = ctx->callback;

    // 检测中断标志
    if (ctx->abort_flag && ctx->abort_flag->load(std::memory_order_relaxed)) {
        return 0;
    }

    std::string chunk(ptr, total_bytes);

    std::istringstream stream(chunk);
    std::string line;

    while (std::getline(stream, line)) {
        // 去掉行尾 \r\n
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }

        // 跳过空行
        if (line.empty()) continue;

        // 只处理 "data: " 开头的行
        if (!line.starts_with("data: ")) continue;

        std::string payload = line.substr(6);

        // ✅ 关键修复：确保 [DONE] 被发出且设置标志
        if (payload == "[DONE]") {
            std::cout << "Done Received" << std::endl;
            if (!ctx->done_sent) {  // 防止重复发送
                ctx->done_sent = true;
                (*callback)(Delta{DeltaType::Done, ""});
            }
            continue;  // ★ 改为 continue，允许继续处理其他可能的行
        }

        // ✅ 添加输入验证：检查是否为有效 JSON 前缀
        if (payload.empty() || (payload[0] != '{' && payload[0] != '[')) {
            std::cerr << "[DEBUG] Skipping invalid payload: " << payload << "\n";
            continue;
        }

        json j = json::parse(payload, nullptr, false);
        if (j.is_discarded()) {
            std::cerr << "[DEBUG] JSON parse failed for: " << payload << "\n";
            continue;
        }

        // 增加防御性编程：检查必要的路径
        if (!j.contains("choices") || !j["choices"].is_array() || j["choices"].empty()) {
            continue;
        }

        auto& delta_obj = j["choices"][0];
        if (!delta_obj.contains("delta") || !delta_obj["delta"].is_object()) {
            continue;
        }

        delta_obj = delta_obj["delta"];

        std::string reasoning;
        if (delta_obj.contains("reasoning_content") && delta_obj["reasoning_content"].is_string()) {
            reasoning = delta_obj["reasoning_content"].get<std::string>();
        }

        std::string content;
        if (delta_obj.contains("content") && delta_obj["content"].is_string()) {
            content = delta_obj["content"].get<std::string>();
        }

        if (!reasoning.empty()) {
            (*callback)(Delta{DeltaType::Reasoning, reasoning});
        }
        if (!content.empty()) {
            (*callback)(Delta{DeltaType::Content, content});
        }
    }

    return total_bytes;
}

// ── LLMClient 实现 ────────────────────────────────────

LLMClient::LLMClient(std::string api_key, std::string base_url, std::string model)
    : api_key_(std::move(api_key))
    , base_url_(std::move(base_url))
    , model_(std::move(model))
{}

void LLMClient::chat_stream(const std::vector<Message>& messages,
                             StreamCallback callback,
                             const ModelParams& params,
                             std::atomic<bool>* abort_flag) {

    json messages_json = json::array();
    for (const auto& msg : messages) {
        messages_json.push_back({
            {"role",    msg.role},
            {"content", msg.content}
        });
    }

    json request_body = {
        {"model",             model_},
        {"stream",            true},
        {"messages",          messages_json},
        {"temperature",       params.temperature},
        {"top_p",             params.top_p},
        {"frequency_penalty", params.frequency_penalty},
        {"presence_penalty",  params.presence_penalty}
    };

    // max_tokens 为 0 时不传，让 API 使用默认值
    if (params.max_tokens > 0) {
        request_body["max_tokens"] = params.max_tokens;
    }

    std::string body_str = request_body.dump();

    CURL* curl = curl_easy_init();
    if (!curl) {
        callback(Delta{DeltaType::Invalid, "[error] libcurl init failed"});
        return;
    }

    struct curl_slist* headers = nullptr;
    std::string auth_header = "Authorization: Bearer " + api_key_;
    headers = curl_slist_append(headers, auth_header.c_str());
    headers = curl_slist_append(headers, "Content-Type: application/json");

    std::string url = base_url_ + "/chat/completions";

    // ★ 构造 context，把 callback 和 abort_flag 一起打包传给 libcurl
    CurlWriteContext ctx{ &callback, abort_flag };

    curl_easy_setopt(curl, CURLOPT_URL,            url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER,     headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS,     body_str.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,  on_curl_data_received);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA,      &ctx);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);

    CURLcode res = curl_easy_perform(curl);

    // ★ CURLE_WRITE_ERROR 是中断时 libcurl 的正常返回，不视为网络错误
    if (res != CURLE_OK && res != CURLE_WRITE_ERROR) {
        std::string err = std::string("[network error] ") + curl_easy_strerror(res);
        callback(Delta{DeltaType::Invalid, err});
    }

    // ★ 若 Done 尚未发出（中断 or 异常），补发一次，保证上层收尾逻辑一定执行
    if (!ctx.done_sent) {
        callback(Delta{DeltaType::Done, ""});
    }

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
}