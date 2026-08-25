cmake_minimum_required(VERSION 3.20)
project(TTPlayerSDL3 VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TTPLAYER_BUILD_TESTS "Build skin parser tests" ON)

find_package(SDL3 CONFIG REQUIRED)
find_package(SDL3_ttf CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBZIP REQUIRED IMPORTED_TARGET libzip)
pkg_check_modules(PUGIXML REQUIRED IMPORTED_TARGET pugixml)

find_path(STB_INCLUDE_DIR
  NAMES stb/stb_image.h
  HINTS ${STB_INCLUDE_DIRS}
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
  SDL3::SDL3
  SDL3_ttf::SDL3_ttf
  PkgConfig::LIBZIP
  PkgConfig::PUGIXML
)
if(UNIX AND NOT APPLE)
    find_package(X11)
    pkg_check_modules(XCURSOR IMPORTED_TARGET xcursor)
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
  target_compile_definitions(${PROJECT_NAME} PRIVATE UNICODE _UNICODE NOMINMAX)
endif()


  add_executable(skin_scan tests/skin_scan.cpp
    src/core/Geometry.cpp
    src/zip/ZipArchive.cpp
    src/xml/XmlSanitizer.cpp
    src/skin/SkinParser.cpp
    src/skin/SkinLoader.cpp
    src/skin/SpriteSheet.cpp
  )
  target_include_directories(skin_scan PRIVATE src ${STB_INCLUDE_DIR})
  target_link_libraries(skin_scan PRIVATE SDL3::SDL3 SDL3_ttf::SDL3_ttf PkgConfig::LIBZIP PkgConfig::PUGIXML)

if(TTPLAYER_BUILD_TESTS)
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
    SDL3::SDL3
    SDL3_ttf::SDL3_ttf
    PkgConfig::LIBZIP
    PkgConfig::PUGIXML
  )
  add_test(NAME skin_parser_test COMMAND skin_parser_test)
endif()
