cmake_minimum_required(VERSION 3.16)
project(mixrguard_standalone_example LANGUAGES CXX)

# 完全独立的 MixrGuard 接入示例工程（零授权 SDK 依赖、零第三方库）
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 1. 构建零依赖构建后封签工具 mixr_seal
add_executable(mixr_seal ../../tools/mixr_seal.cpp)
target_compile_definitions(mixr_seal PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)

# 2. 构建你的商业程序（Release 自动开启 CFG + 构建后白盒静态封签）
add_executable(standalone_app standalone_app.cpp standalone_app.rc)
add_dependencies(standalone_app mixr_seal)
target_compile_definitions(standalone_app PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
    target_compile_options(standalone_app PRIVATE /utf-8 /W4 /WX $<$<CONFIG:Release>:/guard:cf>)
    target_link_options(standalone_app PRIVATE $<$<CONFIG:Release>:/GUARD:CF /CETCOMPAT /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT>)
endif()

# 3. Release 构建后自动写入 .text 8 分片 + EntryPoint/TLS 白盒静默封签（Debug 自动跳过，不干扰 F5 调试）
add_custom_command(TARGET standalone_app POST_BUILD
    COMMAND cmd /c "if /I not \"$<CONFIG>\"==\"Debug\" \"$<TARGET_FILE:mixr_seal>\" \"$<TARGET_FILE:standalone_app>\""
    COMMENT "Sealing standalone_app with mixr_seal (non-Debug)..."
)
