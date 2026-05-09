#pragma once
#include <string>

struct Message {
    std::string role;
    std::string content;

    Message(std::string r, std::string c)
        : role(std::move(r)), content(std::move(c)) {}
};