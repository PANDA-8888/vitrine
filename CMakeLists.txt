cmake_minimum_required(VERSION 3.24)
project(Vitrine LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # no redistributable needed
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
foreach(c DEBUG RELEASE RELWITHDEBINFO)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${c} ${CMAKE_BINARY_DIR}/bin)
endforeach()

add_compile_definitions(UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00 _CRT_SECURE_NO_WARNINGS)
if(MSVC)
  add_compile_options(/W4 /wd4100 /wd4458 /utf-8 /permissive- /EHsc /MP /guard:cf $<$<CONFIG:Release>:/Zi>)
  add_link_options(/guard:cf /CETCOMPAT $<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
  set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
endif()

add_library(vitrine_core STATIC src/core/widget.cpp third_party/miniz/miniz.c)
target_compile_definitions(vitrine_core PUBLIC MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
add_library(vitrine_ui STATIC src/ui/base.cpp src/ui/gfx.cpp src/ui/glass.cpp src/ui/window.cpp src/ui/uia.cpp)
target_precompile_headers(vitrine_ui PUBLIC src/ui/pch.h)
target_link_libraries(vitrine_ui PUBLIC vitrine_core windowsapp d2d1 d3d11 dwrite dxgi dwmapi dxguid ole32 oleaut32 shell32 shlwapi
  user32 gdi32 advapi32 uiautomationcore propsys windowscodecs imm32 version CoreMessaging uuid)

function(vitrine_app name resource)
  add_executable(${name} WIN32 ${ARGN} res/${resource}.rc)
  set_source_files_properties(res/${resource}.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/res/app.rc;${CMAKE_SOURCE_DIR}/third_party/inter/Inter.ttf;${CMAKE_SOURCE_DIR}/res/app.manifest;${CMAKE_SOURCE_DIR}/src/version.h")
  if(MSVC)
    target_link_options(${name} PRIVATE /MANIFEST:NO)
  endif()
endfunction()

vitrine_app(Vitrine vitrine-shell src/shell/main.cpp src/shell/edges.cpp src/shell/hub.cpp src/shell/apps.cpp src/shell/dock.cpp src/shell/topbar.cpp
  src/shell/island.cpp src/shell/snapper.cpp src/shell/panels.cpp src/shell/widgets.cpp src/shell/settings.cpp)
target_link_libraries(Vitrine PRIVATE vitrine_ui powrprof wtsapi32)
vitrine_app(VitrineGuard vitrine-guard src/guard/main.cpp)
target_link_libraries(VitrineGuard PRIVATE user32 shell32 advapi32)
if(EXISTS ${CMAKE_SOURCE_DIR}/src/files/main.cpp)
  file(GLOB files_src CONFIGURE_DEPENDS src/files/*.cpp)
  vitrine_app(VitrineFiles vitrine-files ${files_src})
  target_link_libraries(VitrineFiles PRIVATE vitrine_ui)
endif()

add_custom_target(widgets_dir ALL COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/widgets ${CMAKE_BINARY_DIR}/bin/widgets)

enable_testing()
add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE vitrine_core)
add_test(NAME core COMMAND core_tests ${CMAKE_SOURCE_DIR}/widgets)
add_executable(e2e tests/e2e.cpp)
target_link_libraries(e2e PRIVATE windowsapp user32 gdi32 ole32 oleaut32 shell32 dwmapi advapi32 windowscodecs psapi pdh)
