cmake_minimum_required(VERSION 3.16)
project(HabaCliTool VERSION 1.0)

# Set the C++ standard to C++17
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Optimized builds by default: the graphics engine relies on -O3 for interactive rates.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
find_package(Threads REQUIRED)

# Test coverage (GCC/Clang, gcov format): instruments every target. Used by scripts/coverage.sh;
# configure a separate build directory with -DCMAKE_BUILD_TYPE=Debug -DHABA_COVERAGE=ON.
option(HABA_COVERAGE "Instrument the build for test coverage (gcov)" OFF)
if(HABA_COVERAGE)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "HABA_COVERAGE needs GCC or Clang")
    endif()
    add_compile_options(--coverage -O0 -g)
    add_link_options(--coverage)
endif()

# ---------------------------------------------------------------------------
# habagfx: 2D/3D modeling, sculpting, rendering & animation engine (C++17,
# multithreaded). Built as a static core (for tools/tests) and a shared
# library with a C ABI (loaded by the Python editor through ctypes).
# ---------------------------------------------------------------------------
set(HABAGFX_SOURCES
    graphics/ThreadPool.cpp
    graphics/Mesh.cpp
    graphics/Scene3D.cpp
    graphics/Canvas2D.cpp
    graphics/Animation.cpp
    graphics/Document.cpp
    graphics/HababIO.cpp
    graphics/ImageIO.cpp
    graphics/Render3D.cpp
    graphics/RayTracer.cpp
    graphics/Render2D.cpp
    graphics/Sculpt.cpp
    graphics/habagfx_c.cpp
)
add_library(habagfx_core STATIC ${HABAGFX_SOURCES})
target_include_directories(habagfx_core PUBLIC graphics)
target_link_libraries(habagfx_core PUBLIC Threads::Threads)

add_library(habagfx SHARED ${HABAGFX_SOURCES})
target_include_directories(habagfx PUBLIC graphics)
target_link_libraries(habagfx PUBLIC Threads::Threads)
set_target_properties(habagfx PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

# ---------------------------------------------------------------------------
# haba_app: toolkit-independent editor core shared by the C++ GUI editor:
# settings, colour themes and i18n (same files as the Python editor) plus the
# 3D/2D/timeline interaction controllers. Unit-tested on every platform.
# ---------------------------------------------------------------------------
add_library(haba_app STATIC
    app/Json.cpp
    app/I18n.cpp
    app/Help.cpp
    app/Themes.cpp
    app/Settings.cpp
    app/Session.cpp
    app/Viewport3D.cpp
    app/Canvas2DEditor.cpp
    app/TimelineModel.cpp
)
target_include_directories(haba_app PUBLIC app)
target_link_libraries(haba_app PUBLIC habagfx_core)

# haba_tissdb: the connector to TissDB, the database of the QuantaTissu project - finds, builds, starts and
# talks to it (app/tissdb/TissDbConnector.h). Usable by any part of the editor.
add_library(haba_tissdb STATIC app/tissdb/TissDbConnector.cpp)
target_include_directories(haba_tissdb PUBLIC app/tissdb)
target_link_libraries(haba_tissdb PUBLIC haba_app Threads::Threads)
if(WIN32)
    target_sources(haba_tissdb PRIVATE app/tissdb/OsWindows.cpp)
    target_compile_definitions(haba_tissdb PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0602)
    target_link_libraries(haba_tissdb PUBLIC ws2_32)
else()
    target_sources(haba_tissdb PRIVATE app/tissdb/OsPosix.cpp)
endif()

# haba_context: the context editor's core - large documents as a graph of pages in TissDB, spell
# checking (Hunspell, loaded at run time; on Windows the system's checker), find and replace.
add_library(haba_context STATIC
    app/context/HabadFile.cpp
    app/context/PageDocument.cpp
    app/context/RichText.cpp
    app/context/SpellChecker.cpp
    app/context/TissDbPages.cpp
)
target_include_directories(haba_context PUBLIC app/context)
target_link_libraries(haba_context PUBLIC haba_tissdb haba_app Threads::Threads)
if(WIN32)
    target_sources(haba_context PRIVATE app/context/SpellWindows.cpp)
    target_compile_definitions(haba_context PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0602)
    target_link_libraries(haba_context PUBLIC ole32 oleaut32 uuid)
else()
    find_package(Iconv REQUIRED)
    target_sources(haba_context PRIVATE app/context/SpellHunspell.cpp)
    target_link_libraries(haba_context PUBLIC Iconv::Iconv ${CMAKE_DL_LIBS})
endif()

include(cmake/tissdb.cmake)

add_executable(habab-tool graphics/habab_tool.cpp)
target_link_libraries(habab-tool PRIVATE habagfx_core)

# Define the executable target and list its source files
add_executable(cli_editor
    editor/cli_editor.cpp
    editor/EditorLogic.cpp
    parser/HabaParser.cpp
    export/html_generator.cpp
    core/StringUtils.cpp
)

# ---------------------------------------------------------------------------
# haba_ui: the editor's own portable widget toolkit (software-rendered into a
# framebuffer) with thin native backends written directly against the OS:
# Xlib + FreeType/fontconfig on Linux/BSD, Cocoa + CoreText on macOS. No
# third-party GUI library. The headless backend is used by the unit tests.
# ---------------------------------------------------------------------------
if(NOT WIN32)  # Windows uses the Win32 editor (editor/win32)
set(HABA_UI_SOURCES
    ui/Painter.cpp
    ui/Toolkit.cpp
    ui/Widgets.cpp
    ui/Platform.cpp
    ui/platform/NullPlatform.cpp
    ui/platform/PlatformDefault.cpp
)
set(HABA_UI_BACKEND "headless")
if(APPLE)
    enable_language(OBJCXX)
    list(APPEND HABA_UI_SOURCES ui/platform/CocoaPlatform.mm)
    set(HABA_UI_BACKEND "cocoa")
elseif(NOT WIN32)
    find_package(X11)
    find_package(Freetype)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(FONTCONFIG QUIET IMPORTED_TARGET fontconfig)
    endif()
    if(X11_FOUND AND X11_Xext_FOUND AND FREETYPE_FOUND AND FONTCONFIG_FOUND)
        list(APPEND HABA_UI_SOURCES ui/platform/X11Platform.cpp)
        set(HABA_UI_BACKEND "x11")
    else()
        message(WARNING "The native editor needs the X11, Xext, FreeType and fontconfig development files "
                        "(Debian/Ubuntu: libx11-dev libxext-dev libfreetype-dev libfontconfig-dev). "
                        "Building gui_editor as a stub.")
    endif()
endif()
add_library(haba_ui STATIC ${HABA_UI_SOURCES})
target_include_directories(haba_ui PUBLIC ui ui/platform)
target_link_libraries(haba_ui PUBLIC haba_app)
if(HABA_UI_BACKEND STREQUAL "x11")
    target_compile_definitions(haba_ui PRIVATE HABA_UI_X11)
    target_link_libraries(haba_ui PRIVATE X11::X11 X11::Xext Freetype::Freetype PkgConfig::FONTCONFIG)
elseif(HABA_UI_BACKEND STREQUAL "cocoa")
    target_compile_definitions(haba_ui PRIVATE HABA_UI_COCOA)
    set_source_files_properties(ui/platform/CocoaPlatform.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(haba_ui PRIVATE "-framework Cocoa" "-framework CoreText" "-framework CoreGraphics")
endif()
message(STATUS "Haba editor UI backend: ${HABA_UI_BACKEND}")
endif()

# The GUI editor: Win32 on Windows (natively or cross-compiled with cmake/mingw-w64-x86_64.cmake);
# the native toolkit editor on Linux/BSD (X11) and macOS (Cocoa).
set(HABA_NATIVE_EDITOR_SOURCES
    editor/native/main.cpp
    editor/native/MainWindow.cpp
    editor/native/NativeUi.cpp
    editor/native/GraphicsCommon.cpp
    editor/native/Editor3DView.cpp
    editor/native/Editor2DView.cpp
    editor/native/PresentationView.cpp
    editor/native/ContextView.cpp
    editor/native/TissDbDialog.cpp
    editor/native/PageEditor.cpp
    editor/native/GraphPanel.cpp
    editor/native/Dialogs.cpp
    parser/HabaParser.cpp
    parser/ScriptAnalyzer.cpp
    export/html_generator.cpp
    core/StringUtils.cpp
    core/ConfigManager.cpp
    core/Crypto.cpp
    network/OAuthClient.cpp
)
if(WIN32)
    # The context editor is the native editor's view on the portable toolkit, inside a child window
    # (editor/win32/ContextPanel). The toolkit and the Win32 editor have different things of the same name in
    # haba::ui, so for this library the toolkit's namespace is renamed to haba::portable_ui.
    add_library(haba_context_panel STATIC
        ui/Painter.cpp
        ui/Toolkit.cpp
        ui/Widgets.cpp
        ui/Platform.cpp
        ui/platform/NullPlatform.cpp
        ui/platform/PlatformDefault.cpp
        ui/platform/Win32Embedded.cpp
        editor/native/ContextView.cpp
        editor/native/PageEditor.cpp
        editor/native/GraphPanel.cpp
        editor/win32/ContextPanel.cpp
    )
    target_include_directories(haba_context_panel PRIVATE ui ui/platform editor/native)
    target_compile_definitions(haba_context_panel PRIVATE ui=portable_ui UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0602)
    target_link_libraries(haba_context_panel PUBLIC haba_context gdi32)

    add_executable(gui_editor WIN32
        editor/gui_editor.cpp
        editor/win32/WinUi.cpp
        editor/win32/GraphicsCommon.cpp
        editor/win32/Editor3DView.cpp
        editor/win32/Editor2DView.cpp
        editor/win32/PresentationView.cpp
        editor/win32/Dialogs.cpp
        editor/win32/TissDbDialog.cpp
        parser/HabaParser.cpp
        parser/ScriptAnalyzer.cpp
        export/html_generator.cpp
        core/StringUtils.cpp
        core/ConfigManager.cpp
        core/Crypto.cpp
        network/OAuthClient.cpp
    )
    target_include_directories(gui_editor PRIVATE editor/win32)
    target_compile_definitions(gui_editor PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)
    target_link_libraries(gui_editor PRIVATE haba_context_panel haba_app comctl32 comdlg32 gdi32 ole32 shell32 ws2_32 winhttp crypt32 advapi32)
    if(MINGW)
        target_link_options(gui_editor PRIVATE -municode)
    endif()
    # Ship the shared translation catalogs and help topics next to the executable.
    add_custom_command(TARGET gui_editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/../p/locales $<TARGET_FILE_DIR:gui_editor>/locales
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/../p/help $<TARGET_FILE_DIR:gui_editor>/help)
elseif(NOT HABA_UI_BACKEND STREQUAL "headless")
    add_executable(gui_editor ${HABA_NATIVE_EDITOR_SOURCES})
    target_include_directories(gui_editor PRIVATE editor/native)
    target_link_libraries(gui_editor PRIVATE haba_ui haba_context haba_app)
    # Run from the build tree with the shared translation catalogs and help topics next to the executable.
    add_custom_command(TARGET gui_editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/../p/locales $<TARGET_FILE_DIR:gui_editor>/locales
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/../p/help $<TARGET_FILE_DIR:gui_editor>/help)
else()
    add_executable(gui_editor editor/gui_editor.cpp)
endif()

add_executable(haba-converter
    export/main.cpp
    parser/HabaParser.cpp
    export/html_generator.cpp
    core/StringUtils.cpp
)

add_executable(sorrel
    sorrel/sorrel_cli.cpp
)

# Set include directories for all targets
set(PACKAGE_INCLUDES
    core
    parser
    editor
    network
    export
    sorrel
)

target_include_directories(cli_editor PRIVATE ${PACKAGE_INCLUDES})
target_include_directories(gui_editor PRIVATE ${PACKAGE_INCLUDES})
target_include_directories(haba-converter PRIVATE ${PACKAGE_INCLUDES})
target_include_directories(sorrel PRIVATE ${PACKAGE_INCLUDES})

# Enable testing with CTest
enable_testing()

# Create a test executable
add_executable(run_tests_cmake
    ../../tests/c/main.cpp
    ../../tests/c/test_haba_parser.cpp
    ../../tests/c/test_script_analyzer.cpp
    ../../tests/c/test_config_manager.cpp
    ../../tests/c/test_html_generator.cpp
    ../../tests/c/test_cli_logic.cpp
    ../../tests/c/test_parser_build.cpp
    ../../tests/c/test_gui_logic.cpp
    ../../tests/c/test_local_model.cpp
    ../../tests/data/test_logging.cpp
    parser/HabaParser.cpp
    parser/ScriptAnalyzer.cpp
    core/ConfigManager.cpp
    network/OAuthClient.cpp
    core/Crypto.cpp
    export/html_generator.cpp
    editor/EditorLogic.cpp
    core/StringUtils.cpp
    editor/cli_editor.cpp
)

# Link include directories to the test executable
target_include_directories(run_tests_cmake PRIVATE
    ${PACKAGE_INCLUDES}
    ../../tests/c/
)
target_compile_definitions(run_tests_cmake PRIVATE TESTING)
if(WIN32)
    target_link_libraries(run_tests_cmake PRIVATE winhttp ws2_32 crypt32 advapi32 shell32)
endif()

# Add a test to be run by CTest
add_test(NAME HabaParserTest COMMAND run_tests_cmake)

# Graphics engine unit tests
add_executable(graphics_tests
    ../../tests/c/graphics_test_main.cpp
    ../../tests/c/test_graphics.cpp
)
target_include_directories(graphics_tests PRIVATE ../../tests/c/)
target_link_libraries(graphics_tests PRIVATE habagfx_core)
add_test(NAME GraphicsTests COMMAND graphics_tests)

# Editor core tests (settings, themes, i18n, interaction controllers)
add_executable(app_tests
    ../../tests/c/graphics_test_main.cpp
    ../../tests/c/test_app.cpp
    core/Crypto.cpp
)
target_include_directories(app_tests PRIVATE ../../tests/c/ core)
target_link_libraries(app_tests PRIVATE haba_app)
target_compile_definitions(app_tests PRIVATE HABA_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../..")
add_test(NAME AppTests COMMAND app_tests)

# OAuth client: URL helpers, the plain-HTTP client and the sign-in flow against a local fake
# identity provider (POSIX sockets; on Windows the client uses WinHTTP).
if(NOT WIN32)
    add_executable(network_tests
        ../../tests/c/graphics_test_main.cpp
        ../../tests/c/test_oauth.cpp
        network/OAuthClient.cpp
        core/Crypto.cpp
        core/StringUtils.cpp
    )
    target_include_directories(network_tests PRIVATE ../../tests/c/ ${PACKAGE_INCLUDES})
    target_link_libraries(network_tests PRIVATE Threads::Threads)
    add_test(NAME NetworkTests COMMAND network_tests)
endif()

# The context editor's document core with an in-memory store, and with a real TissDB when one is
# installed ($QUANTA_HABA_TISSDB, ~/.quanta_haba/tissdb or the PATH; those tests are skipped otherwise).
add_executable(context_tests
    ../../tests/c/graphics_test_main.cpp
    ../../tests/c/test_context.cpp
    ../../tests/c/test_tissdb.cpp
)
target_include_directories(context_tests PRIVATE ../../tests/c/)
if(WIN32)
    target_sources(context_tests PRIVATE ../../tests/c/test_spell_windows.cpp)
    target_compile_definitions(context_tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0602)
endif()
target_link_libraries(context_tests PRIVATE haba_context)
add_test(NAME ContextTests COMMAND context_tests)

# The X11 backend with a real display (passes without running anything when DISPLAY is unset).
if(NOT WIN32 AND HABA_UI_BACKEND STREQUAL "x11")
    add_executable(x11_tests
        ../../tests/c/graphics_test_main.cpp
        ../../tests/c/test_x11.cpp
    )
    target_include_directories(x11_tests PRIVATE ../../tests/c/)
    target_link_libraries(x11_tests PRIVATE haba_ui X11::X11 Threads::Threads)
    add_test(NAME X11Tests COMMAND x11_tests)
endif()

# Benchmark of the native editor against the Python editor (needs a display; see bench/README.md)
if(NOT WIN32 AND HABA_UI_BACKEND STREQUAL "x11")
    add_executable(editor_bench EXCLUDE_FROM_ALL
        bench/editor_bench.cpp
        editor/native/NativeUi.cpp
        editor/native/GraphicsCommon.cpp
        editor/native/Editor3DView.cpp
        editor/native/Editor2DView.cpp
        editor/native/PresentationView.cpp
        editor/native/Dialogs.cpp
        parser/HabaParser.cpp
        parser/ScriptAnalyzer.cpp
        core/StringUtils.cpp
    )
    target_include_directories(editor_bench PRIVATE editor/native ${PACKAGE_INCLUDES})
    target_link_libraries(editor_bench PRIVATE haba_ui haba_app)
endif()

# Toolkit + native editor views, exercised headlessly (no display needed)
if(NOT WIN32)
    add_executable(ui_tests
        ../../tests/c/graphics_test_main.cpp
        ../../tests/c/test_ui.cpp
        ../../tests/c/test_context_view.cpp
        editor/native/NativeUi.cpp
        editor/native/GraphicsCommon.cpp
        editor/native/Editor3DView.cpp
        editor/native/Editor2DView.cpp
        editor/native/PresentationView.cpp
        editor/native/ContextView.cpp
        editor/native/TissDbDialog.cpp
        editor/native/PageEditor.cpp
        editor/native/GraphPanel.cpp
        editor/native/Dialogs.cpp
        editor/native/MainWindow.cpp
        parser/HabaParser.cpp
        parser/ScriptAnalyzer.cpp
        export/html_generator.cpp
        core/StringUtils.cpp
        core/ConfigManager.cpp
        core/Crypto.cpp
        network/OAuthClient.cpp
    )
    target_include_directories(ui_tests PRIVATE ../../tests/c/ editor/native ${PACKAGE_INCLUDES})
    target_link_libraries(ui_tests PRIVATE haba_ui haba_context haba_app)
    target_compile_definitions(ui_tests PRIVATE HABA_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../..")
    add_test(NAME UiTests COMMAND ui_tests)
endif()

# Behaviour-driven tests: Gherkin features in tests/bdd/features run by a standard-library-only
# C++ runner (tests/bdd/bdd.h) against the parser, engine, editor controllers and toolkit.
if(NOT WIN32)
    file(GLOB HABA_BDD_STEPS ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bdd/steps/*.cpp)
    add_executable(bdd_tests
        ../../tests/bdd/bdd_main.cpp
        ${HABA_BDD_STEPS}
        parser/HabaParser.cpp
        parser/ScriptAnalyzer.cpp
        export/html_generator.cpp
        core/StringUtils.cpp
        core/ConfigManager.cpp
        core/Crypto.cpp
        network/OAuthClient.cpp
    )
    target_include_directories(bdd_tests PRIVATE ../../tests/bdd ${PACKAGE_INCLUDES})
    target_link_libraries(bdd_tests PRIVATE haba_ui haba_app)
    target_compile_definitions(bdd_tests PRIVATE
        HABA_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../.."
        HABA_BDD_FEATURES="${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bdd/features")
    add_test(NAME BddTests COMMAND bdd_tests --quiet)
endif()

# habab-tool CLI smoke tests
add_test(NAME HababToolNew COMMAND habab-tool new anim3d ${CMAKE_CURRENT_BINARY_DIR}/smoke.habab --demo)
add_test(NAME HababToolInfo COMMAND habab-tool info ${CMAKE_CURRENT_BINARY_DIR}/smoke.habab)
add_test(NAME HababToolRender COMMAND habab-tool render ${CMAKE_CURRENT_BINARY_DIR}/smoke.habab
         ${CMAKE_CURRENT_BINARY_DIR}/smoke.png --width 160 --height 120 --frame 24)
set_tests_properties(HababToolInfo HababToolRender PROPERTIES DEPENDS HababToolNew)
# Every command of the command-line tools, with their error paths (scripted; not under an emulator).
if(NOT CMAKE_CROSSCOMPILING)
    add_test(NAME CliTools COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:habab-tool> -DCONVERTER=$<TARGET_FILE:haba-converter>
             -DSORREL=$<TARGET_FILE:sorrel> -DCLI_EDITOR=$<TARGET_FILE:cli_editor> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli_tools_work
             -P ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/c/cli_tools_test.cmake)
endif()


# A message to the user on how to build
message(STATUS "--------------------------------------------------")
message(STATUS "Haba CLI Tool build instructions:")
message(STATUS "1. Install CMake and a C++ compiler.")
message(STATUS "2. Run the following commands from the 'src/c' directory:")
message(STATUS "   mkdir build")
message(STATUS "   cd build")
message(STATUS "   cmake ..")
message(STATUS "   cmake --build .")
message(STATUS "--------------------------------------------------")
