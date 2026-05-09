#pragma once

#include "llm_client.hpp"
#include <string>
#include <deque>
#include <vector>
#include <functional>

class MemoryManager {
public:
    /// @param llm_client      用于摘要的 LLM 客户端（可与聊天共用同一个）
    /// @param max_short_turns  短期记忆保留的最大轮数
    /// @param compress_turns   每次压缩的轮数
    /// @param system_prompt    永久系统提示词
    MemoryManager(LLMClient& llm_client,
                 size_t max_short_turns,   // 触发压缩的阈值（原来是5，建议加大）
                 size_t compress_turns,    // 新增：每次压缩的轮数
                 std::string system_prompt = "");

    /// 将用户消息加入短期记忆
    void add_user_message(const std::string& content);

    /// 将助手回复加入短期记忆
    void add_assistant_message(const std::string& content);

    /// 构建发送给 LLM 的完整 context
    std::vector<Message> build_context() const;

    /// 重置所有记忆（新建对话时调用）
    void reset();

    /// 设置 system prompt
    void set_system_prompt(const std::string& prompt);

    /// 获取长期记忆摘要（用于前端保存/恢复）
    const std::string& get_summary() const { return summary_; }

    /// 设置长期记忆摘要（用于从前端恢复对话）
    void set_summary(const std::string& summary) { summary_ = summary; }

    /// 获取短期记忆（用于前端保存/恢复）
    const std::deque<Message>& get_short_term() const { return short_term_; }

    /// 恢复短期记忆（用于从前端恢复对话）
    void set_short_term(const std::deque<Message>& messages) { short_term_ = messages; }

private:
    /// 检查短期记忆是否超限，超限则触发摘要压缩
    void maybe_compress();

    /// 调用 LLM 对一组消息生成摘要，同步阻塞
    std::string summarize(const std::vector<Message>& messages);

    LLMClient& llm_client_;
    size_t max_short_turns_;       // 短期记忆最大轮数
    std::string system_prompt_;    // 永久 system prompt
    std::string summary_;          // 长期记忆（摘要文本）
    size_t compress_turns_;          // 新增
    std::deque<Message> short_term_; // 短期记忆（最近 N 轮原文）
};