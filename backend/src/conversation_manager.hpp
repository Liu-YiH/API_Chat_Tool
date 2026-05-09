#pragma once
#include <atomic>

#include "llm_client.hpp"
#include "memory_manager.hpp"
#include <string>

class ConversationManager {
public:
    ConversationManager(LLMClient& llm_client,
                        size_t max_short_turns = 10,
                        size_t compress_turns  = 4,
                        const std::string& system_prompt = "");

    void chat(const std::string& user_message,
          StreamCallback callback,
          std::atomic<bool>& abort_flag);   // ★ 新增
    void reset();
    void restore(const std::string& summary, const std::vector<Message>& short_term);
    void set_system_prompt(const std::string& prompt);

    // ★ 新增
    void set_params(const ModelParams& params) { params_ = params; }
    const ModelParams& get_params() const { return params_; }

    const std::string& get_summary() const { return memory_.get_summary(); }
    const std::deque<Message>& get_short_term() const { return memory_.get_short_term(); }

private:
    LLMClient& llm_client_;
    MemoryManager memory_;
    ModelParams params_;   // ★ 新增
};