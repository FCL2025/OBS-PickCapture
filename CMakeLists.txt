cmake_minimum_required(VERSION 3.24)

project(obs-pickcapture VERSION 0.2.0 LANGUAGES CXX)

if(NOT WIN32)
  message(FATAL_ERROR "obs-pickcapture 只支援 Windows（依賴 DWM、Win32 視窗列舉與 monitor_capture）。")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# OBS SDK：標頭來自 obs-studio 原始碼，匯入函式庫由 tools/Make-ObsLib.ps1 產生
# ---------------------------------------------------------------------------
set(OBS_SRC_DIR "${CMAKE_SOURCE_DIR}/third_party/obs-src" CACHE PATH "obs-studio 原始碼目錄（只需 libobs/）")
set(OBS_LIB_DIR "${CMAKE_SOURCE_DIR}/third_party/obs-lib" CACHE PATH "obs.lib 所在目錄")

if(NOT EXISTS "${OBS_SRC_DIR}/libobs/obs-module.h")
  message(FATAL_ERROR
    "找不到 libobs 標頭（${OBS_SRC_DIR}/libobs）。\n"
    "請執行：git clone --filter=blob:none --no-checkout --depth 1 --branch <OBS 版本> "
    "https://github.com/obsproject/obs-studio third_party/obs-src "
    "&& cd third_party/obs-src && git sparse-checkout set libobs && git checkout")
endif()

if(NOT EXISTS "${OBS_LIB_DIR}/obs.lib")
  message(FATAL_ERROR "找不到 ${OBS_LIB_DIR}/obs.lib。請先執行 tools/Make-ObsLib.ps1。")
endif()

if(NOT EXISTS "${OBS_LIB_DIR}/obs-frontend-api.lib" OR NOT EXISTS "${OBS_SRC_DIR}/frontend/api/obs-frontend-api.h")
  message(FATAL_ERROR "找不到 obs-frontend-api 的匯入函式庫或標頭。請執行 tools/Build.ps1，它會自動補齊。")
endif()

# 來源工具列上的下拉選單是 Qt 元件。只需要標頭與匯入函式庫，執行時用 OBS 自帶的 Qt DLL。
set(QT_DIR_ROOT "${CMAKE_SOURCE_DIR}/third_party/qt6" CACHE PATH "Qt 6 開發檔目錄（tools/Get-Qt.ps1 會下載）")
list(PREPEND CMAKE_PREFIX_PATH "${QT_DIR_ROOT}")
find_package(Qt6 REQUIRED COMPONENTS Widgets)

if(EXISTS "${OBS_LIB_DIR}/obs-version.txt")
  file(READ "${OBS_LIB_DIR}/obs-version.txt" _obs_lib_version)
  string(STRIP "${_obs_lib_version}" _obs_lib_version)
  message(STATUS "obs.lib 來自 OBS Studio ${_obs_lib_version}")
endif()

configure_file(cmake/obsconfig.h.in "${CMAKE_BINARY_DIR}/obs-generated/obsconfig.h" COPYONLY)

add_library(libobs SHARED IMPORTED)
set_target_properties(libobs PROPERTIES
  IMPORTED_IMPLIB "${OBS_LIB_DIR}/obs.lib"
  IMPORTED_LOCATION "${OBS_LIB_DIR}/obs.lib")
target_include_directories(libobs SYSTEM INTERFACE
  "${OBS_SRC_DIR}/libobs"
  "${CMAKE_BINARY_DIR}/obs-generated")

add_library(obs-frontend-api SHARED IMPORTED)
set_target_properties(obs-frontend-api PROPERTIES
  IMPORTED_IMPLIB "${OBS_LIB_DIR}/obs-frontend-api.lib"
  IMPORTED_LOCATION "${OBS_LIB_DIR}/obs-frontend-api.lib")
target_include_directories(obs-frontend-api SYSTEM INTERFACE "${OBS_SRC_DIR}/frontend/api")

# ---------------------------------------------------------------------------
# 外掛本體
# ---------------------------------------------------------------------------
add_library(${PROJECT_NAME} MODULE)

target_sources(${PROJECT_NAME} PRIVATE
  src/plugin-main.cpp
  src/plugin-support.cpp
  src/plugin-support.hpp
  src/pick-capture-source.cpp
  src/pick-capture-source.hpp
  src/monitor-pool.cpp
  src/monitor-pool.hpp
  src/win/geometry.cpp
  src/win/geometry.hpp
  src/win/window-list.cpp
  src/win/window-list.hpp
  src/win/corners.cpp
  src/win/corners.hpp
  src/picker/picker.cpp
  src/picker/picker.hpp
  src/picker/picker-paint.cpp
  src/picker/picker-paint.hpp
  src/ui/window-toolbar.cpp
  src/ui/window-toolbar.hpp
)

target_include_directories(${PROJECT_NAME} PRIVATE
  "${CMAKE_SOURCE_DIR}/src"
  "${CMAKE_BINARY_DIR}/generated")

target_compile_definitions(${PROJECT_NAME} PRIVATE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
  UNICODE
  _UNICODE
  _CRT_SECURE_NO_WARNINGS)

target_link_libraries(${PROJECT_NAME} PRIVATE
  libobs
  obs-frontend-api
  Qt6::Widgets
  dwmapi
  user32
  gdi32
  msimg32
  gdiplus
  shcore
  shlwapi)

if(MSVC)
  # /external:W0 讓 libobs 標頭自己的警告（C4201 等）不要淹沒我們的警告
  target_compile_options(${PROJECT_NAME} PRIVATE /W4 /permissive- /utf-8 /MP /external:W0)
  # OBS 外掛的檔名不能有 lib 前綴，且必須是 .dll
  set_target_properties(${PROJECT_NAME} PROPERTIES PREFIX "" SUFFIX ".dll")
endif()

configure_file(src/plugin-support.hpp.in "${CMAKE_BINARY_DIR}/generated/plugin-support.generated.hpp" @ONLY)

# ---------------------------------------------------------------------------
# 建置後自動部署到使用者的 OBS 外掛目錄（方便開發，可用 -DDEPLOY_TO_OBS=OFF 關閉）
# ---------------------------------------------------------------------------
option(DEPLOY_TO_OBS "建置後複製到 OBS 的使用者外掛目錄" ON)

if(DEPLOY_TO_OBS)
  # OBS 32 在 Windows 是用 GetProgramDataPath()（%PROGRAMDATA%）掃描使用者外掛，
  # 不是舊版的 %APPDATA%。見 obs-studio frontend/widgets/OBSBasic.cpp 的
  # AddExtraModulePaths()。放錯地方 OBS 會完全不理你，log 裡也不會有任何訊息。
  set(_deploy_root "$ENV{PROGRAMDATA}/obs-studio/plugins/${PROJECT_NAME}")
  add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_deploy_root}/bin/64bit"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${PROJECT_NAME}>" "${_deploy_root}/bin/64bit/"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/data" "${_deploy_root}/data"
    COMMENT "部署到 ${_deploy_root}")
endif()

# ---------------------------------------------------------------------------
# 驗證用的獨立探針（不屬於外掛，也不連結 libobs）
#   cmake --build build --config RelWithDebInfo --target pickcapture-probe
# ---------------------------------------------------------------------------
add_executable(pickcapture-probe EXCLUDE_FROM_ALL
  tools/geometry-probe.cpp
  src/win/geometry.cpp
  src/win/corners.cpp)

target_include_directories(pickcapture-probe PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_compile_definitions(pickcapture-probe PRIVATE
  WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(pickcapture-probe PRIVATE dwmapi user32 gdi32 shcore)

if(MSVC)
  target_compile_options(pickcapture-probe PRIVATE /W4 /permissive- /utf-8)
endif()

# ---------------------------------------------------------------------------
# 選取覆蓋層的煙霧測試（不屬於外掛）
#   cmake --build build --config RelWithDebInfo --target picker-probe
#   build\RelWithDebInfo\picker-probe.exe --auto
# ---------------------------------------------------------------------------
add_executable(picker-probe EXCLUDE_FROM_ALL
  tools/picker-probe.cpp
  src/plugin-support.cpp
  src/picker/picker.cpp
  src/picker/picker-paint.cpp
  src/win/geometry.cpp
  src/win/corners.cpp
  src/win/window-list.cpp)

target_include_directories(picker-probe PRIVATE
  "${CMAKE_SOURCE_DIR}/src"
  "${CMAKE_BINARY_DIR}/generated")
target_compile_definitions(picker-probe PRIVATE
  WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(picker-probe PRIVATE
  libobs dwmapi user32 gdi32 msimg32 gdiplus shcore shlwapi)

if(MSVC)
  target_compile_options(picker-probe PRIVATE /W4 /permissive- /utf-8 /external:W0)
endif()
