#include "memory_manager.hpp"
#include <sstream>
#include <iostream>

MemoryManager::MemoryManager(LLMClient& llm_client,
                             size_t max_short_turns,
                             size_t compress_turns,
                             std::string system_prompt)
    : llm_client_(llm_client)
    , max_short_turns_(max_short_turns)
    , compress_turns_(compress_turns)
    , system_prompt_(std::move(system_prompt))
{}

void MemoryManager::add_user_message(const std::string& content) {
    short_term_.push_back({"user", content});
}

void MemoryManager::add_assistant_message(const std::string& content) {
    short_term_.push_back({"assistant", content});
    // 助手回复完成后才检查是否需要压缩（保证一轮完整）
    maybe_compress();
}

std::vector<Message> MemoryManager::build_context() const {
    std::vector<Message> context;

    // 第一层：System Prompt（永久）
    if (!system_prompt_.empty()) {
        context.push_back({"system", system_prompt_});
    }

    // 第二层：长期记忆摘要
    if (!summary_.empty()) {
        context.push_back({"system",
            "以下是之前对话的摘要，请参考这些信息保持连贯性：\n" + summary_});
    }

    // 第三层：短期记忆（最近 N 轮原文）
    for (const auto& msg : short_term_) {
        context.push_back(msg);
    }

    return context;
}

void MemoryManager::reset() {
    summary_.clear();
    short_term_.clear();
}

void MemoryManager::set_system_prompt(const std::string& prompt) {
    system_prompt_ = prompt;
}

void MemoryManager::maybe_compress() {
    size_t max_messages = max_short_turns_ * 2;

    if (short_term_.size() <= max_messages) {
        return; // 未超限，无需压缩
    }

    // 每次固定压缩 compress_turns_ 轮，而非"超出多少压多少"
    size_t to_compress = compress_turns_ * 2;

    // 边界保护
    if (to_compress > short_term_.size()) {
        to_compress = (short_term_.size() / 2) * 2;
    }

    std::vector<Message> old_messages(short_term_.begin(),
                                       short_term_.begin() + to_compress);
    short_term_.erase(short_term_.begin(),
                      short_term_.begin() + to_compress);

    std::string new_summary = summarize(old_messages);

    if (new_summary.empty()) {
        std::cerr << "[MemoryManager] 摘要生成失败，旧消息已丢弃\n";
        return;
    }

    if (summary_.empty()) {
        summary_ = new_summary;
    } else {
        summary_ = summary_ + "\n\n" + new_summary;
    }

    std::cout << "[MemoryManager] 压缩完成: 压缩了 " << (to_compress / 2)
              << " 轮，短期剩余 " << (short_term_.size() / 2)
              << " 轮，摘要长度: " << summary_.size() << " 字符\n";
}

std::string MemoryManager::summarize(const std::vector<Message>& messages) {
    // 构造摘要请求
    std::ostringstream conversation_text;
    for (const auto& msg : messages) {
        if (msg.role == "user") {
            conversation_text << "用户: " << msg.content << "\n";
        } else if (msg.role == "assistant") {
            conversation_text << "助手: " << msg.content << "\n";
        }
    }

    std::vector<Message> summarize_context = {
        {"system", "你是一个对话摘要助手。请将以下对话内容压缩为简洁的摘要，"
                   "保留关键信息、用户偏好和重要结论。摘要应当使用第三人称描述。"
                   "不要遗漏任何重要的事实或决定。"},
        {"user", "请为以下对话生成摘要：\n\n" + conversation_text.str()}
    };

    // 如果已有旧摘要，也提供给 LLM 参考，以便合并
    if (!summary_.empty()) {
        summarize_context[1].content =
            "已有的历史摘要：\n" + summary_ +
            "\n\n请将以下新对话内容整合进摘要中：\n\n" + conversation_text.str();
    }

    // 同步调用 LLM（阻塞）
    std::string result;
    llm_client_.chat_stream(summarize_context,
        [&result](const Delta& delta) {
            if (delta.type == DeltaType::Content && !delta.text.empty()) {
                result += delta.text;
            }
            // Reasoning 和 Done 不需要处理
        }
    );

    return result;
}