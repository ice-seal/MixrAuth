cmake_minimum_required(VERSION 3.16)
project(mixrauth_cpp_sdk LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "MixrAuth C++ SDK currently targets Windows (WinHTTP + BCrypt).")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# SDK 静态库（零第三方依赖）
add_library(mixrauth STATIC
    mixrauth.h
    mixrauth.cpp
)
target_include_directories(mixrauth PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(mixrauth PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
    target_compile_options(mixrauth PRIVATE /utf-8 /W4 /WX $<$<CONFIG:Release>:/guard:cf>)
endif()

# 构建后静态封签工具（零第三方依赖）
add_executable(mixr_seal tools/mixr_seal.cpp)
target_compile_definitions(mixr_seal PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
    target_compile_options(mixr_seal PRIVATE /utf-8 /W4 /WX)
endif()

# 单文件全功能控制台示例（含标准 PE VS_VERSION_INFO 商业版权资源，Release 构建后自动静态封签）
add_executable(mixrauth_demo main.cpp app.rc)
add_dependencies(mixrauth_demo mixr_seal)
target_link_libraries(mixrauth_demo PRIVATE mixrauth)
target_compile_definitions(mixrauth_demo PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
    target_compile_options(mixrauth_demo PRIVATE /utf-8 /W4 /WX $<$<CONFIG:Release>:/guard:cf>)
    target_link_options(mixrauth_demo PRIVATE $<$<CONFIG:Release>:/GUARD:CF /CETCOMPAT /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT>)
endif()
add_custom_command(TARGET mixrauth_demo POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E echo "Sealing $<TARGET_FILE:mixrauth_demo>..."
    COMMAND $<TARGET_FILE:mixr_seal> $<TARGET_FILE:mixrauth_demo>
    COMMENT "Running mixr_seal post-build static integrity seal"
)
