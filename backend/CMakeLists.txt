cmake_minimum_required(VERSION 3.20)
project(llm_backend CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

cmake_policy(SET CMP0167 NEW)

# 修复问题二：告诉 MSVC 用 UTF-8 读取所有源文件
# 修复问题三：指定目标 Windows 版本为 Windows 10
add_compile_options(
        $<$<CXX_COMPILER_ID:MSVC>:/utf-8>
)
add_compile_definitions(
        _WIN32_WINNT=0x0A00  # Windows 10
)

find_package(Boost CONFIG REQUIRED COMPONENTS system)
find_package(CURL REQUIRED)
find_package(nlohmann_json REQUIRED)

add_executable(llm_backend
        src/main.cpp
        src/ws_server.cpp
        src/llm_client.cpp
        src/conversation_manager.cpp
        src/memory_manager.cpp
)

target_link_libraries(llm_backend PRIVATE
        Boost::system
        CURL::libcurl
        nlohmann_json::nlohmann_json
)

if(WIN32)
    target_link_libraries(llm_backend PRIVATE ws2_32 mswsock)
endif()