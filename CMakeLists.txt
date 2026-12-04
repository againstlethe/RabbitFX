cmake_minimum_required(VERSION 3.28...3.31)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" ON)
option(ENABLE_QT "Use Qt functionality" ON)

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)

find_package(libobs REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::libobs)

if(ENABLE_FRONTEND_API)
  find_package(obs-frontend-api REQUIRED)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::obs-frontend-api)
endif()

if(ENABLE_QT)
  find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
  set_target_properties(
    ${CMAKE_PROJECT_NAME}
    PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON
  )
endif()

if(OS_WINDOWS)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE user32 gdi32 winhttp)
endif()

target_sources(
  ${CMAKE_PROJECT_NAME}
  PRIVATE
    src/plugin-main.cpp
    src/filter/fx-params.hpp
    src/filter/fx-params.cpp
    src/filter/scene-splitter.hpp
    src/filter/scene-splitter.cpp
    src/filter/render-graph.hpp
    src/filter/render-graph.cpp
    src/filter/anime-filter.hpp
    src/filter/anime-filter.cpp
    src/filter/beat-detector.hpp
    src/filter/beat-detector.cpp
    src/lut/cube-lut.hpp
    src/lut/cube-lut.cpp
    src/preset/preset-manager.hpp
    src/preset/preset-manager.cpp
    src/preset/asset-downloader.hpp
    src/preset/asset-downloader.cpp
    src/preset/scene-asset-loader.hpp
    src/preset/scene-asset-loader.cpp
    src/ui/i18n.hpp
    src/ui/i18n.cpp
    src/ui/ui-widgets.hpp
    src/ui/ui-widgets.cpp
    src/ui/light-dial-widget.hpp
    src/ui/light-dial-widget.cpp
    src/ui/optics-dock.hpp
    src/ui/optics-dock.cpp
    src/ui/preset-studio-dialog.hpp
    src/ui/preset-studio-dialog.cpp
)

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})
