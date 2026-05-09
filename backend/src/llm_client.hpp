#pragma once
#include <string>
#include <vector>
#include <functional>
#include <atomic>

struct Message {
    std::string role;
    std::string content;
};

enum class DeltaType { Content, Reasoning, Done, Invalid };

struct Delta {
    DeltaType   type;
    std::string text;
};

using StreamCallback = std::function<void(const Delta&)>;

struct ModelParams {
    float temperature       = 1.0f;
    float top_p             = 1.0f;
    float frequency_penalty = 0.0f;
    float presence_penalty  = 0.0f;
    int   max_tokens        = 4096;   // 0 表示不限制
};

class LLMClient {
public:
    explicit LLMClient(std::string api_key,
                       std::string base_url = "https://api.deepseek.com",
                       std::string model = "deepseek-v4-pro");

    void chat_stream(const std::vector<Message>& messages,
                     StreamCallback callback,
                     const ModelParams& params     = ModelParams{},
                     std::atomic<bool>* abort_flag = nullptr);  // ★ 新增，有默认值

private:
    std::string api_key_;
    std::string base_url_;
    std::string model_;
};