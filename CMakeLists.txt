cmake_minimum_required(VERSION 3.16)
project(voxel_launcher LANGUAGES CXX)

if(APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 只编核心（自检/CI）时可关掉 GUI，避免依赖 GTK/WebKit
option(VOXEL_GUI "Build the GUI launcher" ON)

if(MSVC)
    # rc.exe 解析 resources.rc 里的相对路径时需要源码根目录
    set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} /I\"${CMAKE_CURRENT_SOURCE_DIR}\"")
endif()

find_package(Threads REQUIRED)

set(VOXEL_CORE_SOURCES
    core/config.cpp
    core/versions.cpp
    core/crypto.cpp
    core/manifest.cpp
    core/auth.cpp
    core/dirs.cpp
    core/proc.cpp
    core/installer.cpp
    core/loader.cpp
    core/mods.cpp
    core/modpack.cpp
    core/vmeta.cpp
    core/oauth.cpp
    core/skin.cpp
    net/http.cpp
    launch/launch.cpp
)

if(WIN32)
    list(APPEND VOXEL_CORE_SOURCES core/crypto_win.cpp platform/process_win.cpp)
else()
    list(APPEND VOXEL_CORE_SOURCES platform/crypto_openssl.cpp platform/process_posix.cpp)
endif()

add_library(voxel-core STATIC ${VOXEL_CORE_SOURCES})
target_include_directories(voxel-core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
target_link_libraries(voxel-core PUBLIC Threads::Threads)

if(WIN32)
    target_compile_definitions(voxel-core PUBLIC UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00)
    target_link_libraries(voxel-core PUBLIC
        winhttp bcrypt crypt32 shell32 shlwapi ole32 advapi32 user32)
else()
    # Termux / 非标准前缀下 CMake 自带的 FindCURL 经常找不到（既没有 cmake config，
    # 头和库也不在 /usr），退回 pkg-config；两条路都不通才报错。
    find_package(CURL QUIET)
    if(NOT CURL_FOUND)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(CURL_PC REQUIRED IMPORTED_TARGET libcurl)
        set(VOXEL_CURL_TARGET PkgConfig::CURL_PC)
    else()
        set(VOXEL_CURL_TARGET CURL::libcurl)
    endif()

    find_package(OpenSSL QUIET)
    if(NOT OPENSSL_FOUND)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(OPENSSL_PC REQUIRED IMPORTED_TARGET openssl)
        set(VOXEL_SSL_TARGETS PkgConfig::OPENSSL_PC)
    else()
        set(VOXEL_SSL_TARGETS OpenSSL::SSL OpenSSL::Crypto)
    endif()

    target_link_libraries(voxel-core PUBLIC ${VOXEL_CURL_TARGET} ${VOXEL_SSL_TARGETS})
endif()

# ---------------------------------------------------------------- 自检 CLI
add_executable(voxel-selftest tools/selftest.cpp)
target_link_libraries(voxel-selftest PRIVATE voxel-core)

# ---------------------------------------------------------------- 下载并发回归测试（Windows 本地回环 HTTP）
if(WIN32 AND VOXEL_GUI)
    add_executable(voxel-download-race-test tools/download_race_test.cpp)
    target_link_libraries(voxel-download-race-test PRIVATE voxel-core ws2_32)
    if(MSVC)
        target_compile_options(voxel-download-race-test PRIVATE /utf-8 /EHsc)
    endif()
endif()

# ---------------------------------------------------------------- 液态玻璃真模糊回归测试（H-1a）
# 纯 CPU 模糊核心：跨平台、无 GUI 依赖
add_executable(voxel-glass-blur-test tools/glass_blur_test.cpp)
target_include_directories(voxel-glass-blur-test PRIVATE app/native)
if(MSVC)
    target_compile_options(voxel-glass-blur-test PRIVATE /utf-8 /EHsc)
endif()
# Gfx 全链路（离屏抓取 → CPU 模糊 → 上传 → 玻璃填充），仅 Windows 原生目标可用
if(WIN32 AND VOXEL_GUI)
    add_executable(voxel-glass-gfx-test tools/glass_gfx_test.cpp app/native/nui.cpp)
    target_include_directories(voxel-glass-gfx-test PRIVATE app/native)
    target_link_libraries(voxel-glass-gfx-test PRIVATE d2d1 dwrite windowscodecs ole32 user32 gdi32)
    if(MSVC)
        target_compile_options(voxel-glass-gfx-test PRIVATE /utf-8 /EHsc)
        target_compile_definitions(voxel-glass-gfx-test PRIVATE UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00)
    endif()
endif()

# ---------------------------------------------------------------- 命令行启动器
# 与 GUI 版共用 core/launch，仅终端呈现不同；Windows/macOS/Linux 同源。
add_executable(voxel-cli
    cli/main.cpp
    cli/ui.cpp
    cli/term.cpp
)
target_link_libraries(voxel-cli PRIVATE voxel-core)
if(MSVC)
    target_compile_options(voxel-cli PRIVATE /utf-8 /EHsc)
endif()

# ---------------------------------------------------------------- GUI
if(VOXEL_GUI AND WIN32)
    # Windows 构建 Direct2D 原生界面（app/native）；Linux / macOS 的桌面宿主见下方
    # legacy/webview/app/linux 与 legacy/webview/app/macos，均不再使用 Windows WebView2。
    add_executable(voxel-launcher-native WIN32
        main_native.cpp
        app/window.cpp
        app/bridge.cpp
        app/commands.cpp
        app/native/nui.cpp
        app/native/shell.cpp
        app/native/shell_ui.cpp
        app/native/shell_ui2.cpp
        resources.rc
    )
    target_include_directories(voxel-launcher-native PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
    target_link_libraries(voxel-launcher-native PRIVATE
        voxel-core d2d1 dwrite windowscodecs imm32)
    if(MSVC)
        target_compile_options(voxel-launcher-native PRIVATE /utf-8 /EHsc)
        target_compile_definitions(voxel-launcher-native PRIVATE _WIN32_WINNT=0x0A00)
    endif()
elseif(VOXEL_GUI AND UNIX AND NOT APPLE)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK3 REQUIRED gtk+-3.0)

    pkg_check_modules(WEBKIT_41 QUIET webkit2gtk-4.1)
    if(WEBKIT_41_FOUND)
        set(WEBKIT_PC webkit2gtk-4.1)
    else()
        pkg_check_modules(WEBKIT_40 REQUIRED webkit2gtk-4.0)
        set(WEBKIT_PC webkit2gtk-4.0)
    endif()

    set(GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
    set(ASSETS_CPP ${GENERATED_DIR}/assets_data.cpp)
    file(GLOB ASSET_INPUTS
        ${CMAKE_CURRENT_SOURCE_DIR}/legacy/webview/src/*
        ${CMAKE_CURRENT_SOURCE_DIR}/assets/*.png)
    add_custom_command(
        OUTPUT ${ASSETS_CPP}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${GENERATED_DIR}
        COMMAND ${CMAKE_COMMAND}
            "-DOUT=${ASSETS_CPP}"
            "-DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}/legacy/webview/src"
            "-DASSETS_DIR=${CMAKE_CURRENT_SOURCE_DIR}/assets"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/legacy/webview/tools/gen_assets.cmake
        DEPENDS ${ASSET_INPUTS} ${CMAKE_CURRENT_SOURCE_DIR}/legacy/webview/tools/gen_assets.cmake
        COMMENT "Generating embedded frontend assets"
        VERBATIM)

    add_executable(voxel-launcher
        legacy/webview/app/linux/main_linux.cpp
        legacy/webview/app/linux/window_gtk.cpp
        legacy/webview/app/linux/webview_webkit.cpp
        legacy/webview/app/linux/bridge_gtk.cpp
        legacy/webview/app/linux/dialogs_gtk.cpp
        legacy/webview/app/linux/assets_linux.cpp
        app/bridge.cpp
        app/commands.cpp
        ${ASSETS_CPP}
    )
    target_include_directories(voxel-launcher PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/legacy/webview
        ${GENERATED_DIR}
        ${GTK3_INCLUDE_DIRS}
        ${WEBKIT_41_INCLUDE_DIRS}
        ${WEBKIT_40_INCLUDE_DIRS})
    target_link_directories(voxel-launcher PRIVATE
        ${GTK3_LIBRARY_DIRS}
        ${WEBKIT_41_LIBRARY_DIRS}
        ${WEBKIT_40_LIBRARY_DIRS})
    target_link_libraries(voxel-launcher PRIVATE
        voxel-core
        ${GTK3_LIBRARIES}
        ${WEBKIT_41_LIBRARIES}
        ${WEBKIT_40_LIBRARIES})
    target_compile_options(voxel-launcher PRIVATE
        ${GTK3_CFLAGS_OTHER}
        ${WEBKIT_41_CFLAGS_OTHER}
        ${WEBKIT_40_CFLAGS_OTHER})
elseif(VOXEL_GUI AND APPLE)
    # macOS 桌面版：Cocoa + WKWebView 宿主，内嵌与 Linux GTK 版相同的 HTML/CSS/JS 前端，
    # 通过同一套 Bridge/Commands 调用 voxel-core；无需 Homebrew 的 GTK/WebKitGTK。
    find_library(COCOA_FRAMEWORK Cocoa REQUIRED)
    find_library(WEBKIT_FRAMEWORK WebKit REQUIRED)

    set(GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
    set(ASSETS_CPP ${GENERATED_DIR}/assets_data.cpp)
    file(GLOB ASSET_INPUTS
        ${CMAKE_CURRENT_SOURCE_DIR}/legacy/webview/src/*
        ${CMAKE_CURRENT_SOURCE_DIR}/assets/*.png)
    add_custom_command(
        OUTPUT ${ASSETS_CPP}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${GENERATED_DIR}
        COMMAND ${CMAKE_COMMAND}
            "-DOUT=${ASSETS_CPP}"
            "-DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}/legacy/webview/src"
            "-DASSETS_DIR=${CMAKE_CURRENT_SOURCE_DIR}/assets"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/legacy/webview/tools/gen_assets.cmake
        DEPENDS ${ASSET_INPUTS} ${CMAKE_CURRENT_SOURCE_DIR}/legacy/webview/tools/gen_assets.cmake
        COMMENT "Generating embedded frontend assets"
        VERBATIM)

    add_executable(voxel-launcher-macos MACOSX_BUNDLE
        legacy/webview/app/macos/main_macos.mm
        legacy/webview/app/linux/assets_linux.cpp
        app/bridge.cpp
        app/commands.cpp
        ${ASSETS_CPP}
    )
    target_include_directories(voxel-launcher-macos PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/legacy/webview
        ${GENERATED_DIR})
    target_link_libraries(voxel-launcher-macos PRIVATE
        voxel-core
        ${COCOA_FRAMEWORK}
        ${WEBKIT_FRAMEWORK})
    set_source_files_properties(legacy/webview/app/macos/main_macos.mm PROPERTIES
        COMPILE_OPTIONS "-fobjc-arc")
    target_compile_definitions(voxel-launcher-macos PRIVATE VOXEL_MACOS_GUI=1)
    set_target_properties(voxel-launcher-macos PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "Voxel Launcher"
        MACOSX_BUNDLE_EXECUTABLE_NAME "voxel-launcher-macos"
        MACOSX_BUNDLE_GUI_IDENTIFIER "io.voxel.launcher"
        MACOSX_BUNDLE_BUNDLE_VERSION "2.6.1"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "2.6.1"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/legacy/webview/app/macos/Info.plist.in")
endif()
