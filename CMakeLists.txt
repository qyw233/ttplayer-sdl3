# Ubuntu 20.04 ships CMake 3.16.  This project only uses features available
# since that release, so keep the baseline compatible with the system toolchain.
cmake_minimum_required(VERSION 3.16)
project(TTPlayerSDL3 VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TTPLAYER_BUILD_TESTS "Build skin parser tests" ON)
option(TTPLAYER_STATIC_LINK "Link a self-contained executable with MinGW" OFF)
if(WIN32 AND DEFINED TTPLAYER_EXPECT_POINTER_SIZE AND
   NOT "${CMAKE_SIZEOF_VOID_P}" STREQUAL "${TTPLAYER_EXPECT_POINTER_SIZE}")
  message(FATAL_ERROR "Compiler pointer size does not match the requested Windows build architecture")
endif()

if(TTPLAYER_STATIC_LINK)
  set(ZLIB_USE_STATIC_LIBS ON)
endif()

find_package(SDL3 CONFIG REQUIRED)
find_package(SDL3_ttf CONFIG REQUIRED)

# Prefer the CMake packages exported by libzip and pugixml.  In particular,
# libzip::zip carries zlib and the required Windows system libraries as
# transitive dependencies.  pkg-config's normal (non --static) result does not
# carry those dependencies and produced broken MinGW link lines.
find_package(libzip CONFIG QUIET)
find_package(pugixml CONFIG QUIET)
if(NOT TARGET libzip::zip OR NOT TARGET pugixml::pugixml)
  find_package(PkgConfig REQUIRED)
endif()

if(TARGET libzip::zip)
  set(LIBZIP_TARGET libzip::zip)
else()
  pkg_check_modules(LIBZIP REQUIRED IMPORTED_TARGET libzip)
  set(LIBZIP_TARGET PkgConfig::LIBZIP)
endif()

if(TARGET pugixml::pugixml)
  set(PUGIXML_TARGET pugixml::pugixml)
else()
  pkg_check_modules(PUGIXML REQUIRED IMPORTED_TARGET pugixml)
  set(PUGIXML_TARGET PkgConfig::PUGIXML)
endif()

find_path(STB_INCLUDE_DIR
  NAMES stb/stb_image.h
  HINTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party" ${STB_INCLUDE_DIRS}
  PATHS /usr/include /usr/local/include)

if(NOT STB_INCLUDE_DIR)
  message(FATAL_ERROR "stb_image.h not found. Install libstb-dev")

endif()

set(SOURCES
  src/main.cpp
  src/app/Application.cpp
  src/core/Geometry.cpp
  src/core/RenderConfig.cpp
  src/zip/ZipArchive.cpp
  src/xml/XmlSanitizer.cpp
  src/skin/SkinParser.cpp
  src/skin/SkinLoader.cpp
  src/skin/SpriteSheet.cpp
  src/render/FontManager.cpp
  src/render/TextureStore.cpp
  src/platform/WindowInputShape.cpp
  src/platform/WindowLayeredSurface.cpp
  src/ui/Control.cpp
  src/ui/Menu.cpp
  src/ui/ScrollBarControl.cpp
  src/ui/SkinSurface.cpp
  src/ui/WindowStateStore.cpp
  src/ui/MainWindowSurface.cpp
  src/ui/EqualizerWindowSurface.cpp
  src/ui/PlaylistWindowSurface.cpp
  src/ui/LyricWindowSurface.cpp
  src/ui/DockManager.cpp
  src/ui/WindowManager.cpp
)

set(HEADERS
  src/app/Application.h
  src/core/Geometry.h
  src/core/RenderConfig.h
  src/core/Log.h
  src/zip/ZipArchive.h
  src/xml/XmlSanitizer.h
  src/skin/SkinTypes.h
  src/skin/SkinParser.h
  src/skin/SkinLoader.h
  src/skin/SpriteSheet.h
  src/render/FontManager.h
  src/render/TextureStore.h
  src/platform/WindowInputShape.h
  src/platform/WindowLayeredSurface.h
  src/ui/Control.h
  src/ui/Menu.h
  src/ui/ScrollBarControl.h
  src/ui/SkinSurface.h
  src/ui/WindowStateStore.h
  src/ui/MainWindowSurface.h
  src/ui/EqualizerWindowSurface.h
  src/ui/PlaylistWindowSurface.h
  src/ui/LyricWindowSurface.h
  src/ui/DockManager.h
  src/ui/WindowManager.h
)

add_executable(${PROJECT_NAME} ${SOURCES} ${HEADERS})
target_include_directories(${PROJECT_NAME} PRIVATE src ${STB_INCLUDE_DIR})
target_link_libraries(${PROJECT_NAME} PRIVATE
  SDL3_ttf::SDL3_ttf
  SDL3::SDL3
  ${LIBZIP_TARGET}
  ${PUGIXML_TARGET}
)
if(MINGW AND TTPLAYER_STATIC_LINK)
  target_link_options(${PROJECT_NAME} PRIVATE -static)
endif()
if(UNIX AND NOT APPLE)
    find_package(X11)
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(XCURSOR IMPORTED_TARGET xcursor)
    endif()
    if(X11_FOUND AND XCURSOR_FOUND)
        target_compile_definitions(${PROJECT_NAME} PRIVATE TTPLAYER_HAS_X11_CURSORS)
        target_link_libraries(${PROJECT_NAME} PRIVATE X11::X11 PkgConfig::XCURSOR)
    endif()
    if(X11_FOUND AND X11_Xshape_FOUND AND X11_Xext_FOUND)
        target_compile_definitions(${PROJECT_NAME} PRIVATE TTPLAYER_HAS_X11_INPUT_SHAPE)
        target_link_libraries(${PROJECT_NAME} PRIVATE X11::X11 X11::Xext)
    endif()
endif()

if(WIN32)
  target_sources(${PROJECT_NAME} PRIVATE src/platform/WindowsRenderer.cpp src/platform/WindowsRenderer.h)
  # UpdateLayeredWindow / CreateDIBSection for the CPU-mode presenter.
  target_link_libraries(${PROJECT_NAME} PRIVATE user32 gdi32 dwmapi)
  target_compile_definitions(${PROJECT_NAME} PRIVATE UNICODE _UNICODE NOMINMAX)
  set_target_properties(${PROJECT_NAME} PROPERTIES WIN32_EXECUTABLE TRUE)
  if(MINGW)
    # UNICODE makes SDL3's single-header entry point define wWinMain.  MinGW
    # otherwise selects its ANSI WinMain startup object even with -mwindows.
    target_link_options(${PROJECT_NAME} PRIVATE -municode)
  endif()
endif()

if(TTPLAYER_BUILD_TESTS)
  add_executable(skin_scan tests/skin_scan.cpp
    src/core/Geometry.cpp
    src/zip/ZipArchive.cpp
    src/xml/XmlSanitizer.cpp
    src/skin/SkinParser.cpp
    src/skin/SkinLoader.cpp
    src/skin/SpriteSheet.cpp
  )
  target_include_directories(skin_scan PRIVATE src ${STB_INCLUDE_DIR})
  target_link_libraries(skin_scan PRIVATE
    SDL3_ttf::SDL3_ttf SDL3::SDL3 ${LIBZIP_TARGET} ${PUGIXML_TARGET}
  )
  if(MINGW AND TTPLAYER_STATIC_LINK)
    target_link_options(skin_scan PRIVATE -static)
  endif()

  enable_testing()
  add_executable(skin_parser_test tests/skin_parser_test.cpp
    src/core/Geometry.cpp
    src/zip/ZipArchive.cpp
    src/xml/XmlSanitizer.cpp
    src/skin/SkinParser.cpp
    src/skin/SkinLoader.cpp
    src/skin/SpriteSheet.cpp
  )
  target_include_directories(skin_parser_test PRIVATE src ${STB_INCLUDE_DIR})
  target_link_libraries(skin_parser_test PRIVATE
    SDL3_ttf::SDL3_ttf
    SDL3::SDL3
    ${LIBZIP_TARGET}
    ${PUGIXML_TARGET}
  )
  if(MINGW AND TTPLAYER_STATIC_LINK)
    target_link_options(skin_parser_test PRIVATE -static)
  endif()
  add_test(NAME skin_parser_test COMMAND skin_parser_test)

  if(WIN32)
    add_executable(windows_platform_test tests/windows_platform_test.cpp
      src/platform/WindowInputShape.cpp src/platform/WindowLayeredSurface.cpp)
    target_include_directories(windows_platform_test PRIVATE src)
    target_compile_definitions(windows_platform_test PRIVATE NOMINMAX)
    target_link_libraries(windows_platform_test PRIVATE SDL3::SDL3 user32 gdi32 dwmapi)
    if(MINGW AND TTPLAYER_STATIC_LINK)
      target_link_options(windows_platform_test PRIVATE -static)
    endif()
    add_test(NAME windows_platform_test COMMAND windows_platform_test)
    add_executable(windows_premultiply_test tests/windows_premultiply_test.cpp)
    target_include_directories(windows_premultiply_test PRIVATE src)
    target_link_libraries(windows_premultiply_test PRIVATE SDL3::SDL3)
    if(MINGW AND TTPLAYER_STATIC_LINK)
      target_link_options(windows_premultiply_test PRIVATE -static)
    endif()
    add_test(NAME windows_premultiply_test COMMAND windows_premultiply_test)
    add_executable(windows_visual_batch_test tests/windows_visual_batch_test.cpp)
    target_include_directories(windows_visual_batch_test PRIVATE src)
    target_compile_definitions(windows_visual_batch_test PRIVATE NOMINMAX)
    target_link_libraries(windows_visual_batch_test PRIVATE SDL3::SDL3)
    if(MINGW AND TTPLAYER_STATIC_LINK)
      target_link_options(windows_visual_batch_test PRIVATE -static)
    endif()
    foreach(backend software direct3d11)
      add_test(NAME windows_${backend}_visual_batch COMMAND windows_visual_batch_test ${backend})
      set_tests_properties(windows_${backend}_visual_batch PROPERTIES RUN_SERIAL TRUE)
    endforeach()
    add_executable(windows_modern_renderer_test tests/windows_modern_renderer_test.cpp
      src/platform/WindowsRenderer.cpp)
    target_include_directories(windows_modern_renderer_test PRIVATE src)
    target_compile_definitions(windows_modern_renderer_test PRIVATE NOMINMAX)
    target_link_libraries(windows_modern_renderer_test PRIVATE SDL3::SDL3 user32 gdi32 dwmapi)
    if(MINGW AND TTPLAYER_STATIC_LINK)
      target_link_options(windows_modern_renderer_test PRIVATE -static)
    endif()
    foreach(backend direct3d11 direct3d12 vulkan)
      add_test(NAME windows_${backend}_animation COMMAND windows_modern_renderer_test ${backend})
      set_tests_properties(windows_${backend}_animation PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE)
    endforeach()
  endif()
endif()
