#include "conversation_manager.hpp"
#include <iostream>

ConversationManager::ConversationManager(LLMClient& llm_client,
                                         size_t max_short_turns,
                                         size_t compress_turns,
                                         const std::string& system_prompt)
    : llm_client_(llm_client)
    , memory_(llm_client, max_short_turns, compress_turns, system_prompt)
{}

void ConversationManager::chat(const std::string& user_message,
                                StreamCallback callback,
                                std::atomic<bool>& abort_flag)
{
    memory_.add_user_message(user_message);
    std::vector<Message> context = memory_.build_context();
    auto full_reply = std::make_shared<std::string>();

    StreamCallback wrapped = [this, full_reply, callback = std::move(callback)]
        (const Delta& delta)
    {
        if (delta.type == DeltaType::Content && !delta.text.empty())
            *full_reply += delta.text;
        if (delta.type == DeltaType::Done)
            memory_.add_assistant_message(*full_reply);
        callback(delta);
    };

    llm_client_.chat_stream(context, std::move(wrapped), params_, &abort_flag); // ★
}

void ConversationManager::reset() {
    memory_.reset();
}

void ConversationManager::restore(const std::string& summary,
                                  const std::vector<Message>& short_term) {
    memory_.reset();
    memory_.set_summary(summary);
    std::deque<Message> dq(short_term.begin(), short_term.end());
    memory_.set_short_term(dq);
}

void ConversationManager::set_system_prompt(const std::string& prompt) {
    memory_.set_system_prompt(prompt);
}