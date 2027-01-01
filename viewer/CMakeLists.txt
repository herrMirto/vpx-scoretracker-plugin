# ScoreTracker Viewer: native window (webview) + loopback API (cpp-httplib) around companion/dist/index.html.
# One static MSVC runtime for the Viewer, its core library and its tests.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(VIEWER_DEPS "${CMAKE_CURRENT_SOURCE_DIR}/../third-party/viewer")
if(NOT EXISTS "${VIEWER_DEPS}/include/webview/webview.h")
   message(FATAL_ERROR "Viewer dependencies missing; run viewer/stage-dependencies.sh first")
endif()
set(VIEWER_HTML "${CMAKE_CURRENT_SOURCE_DIR}/../companion/dist/index.html" CACHE FILEPATH "Built single-file Viewer interface")
if(NOT EXISTS "${VIEWER_HTML}")
   message(FATAL_ERROR "Viewer interface missing; run: npm --prefix companion ci && npm --prefix companion run build")
endif()
set(VIEWER_HTML_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/ViewerHtml.cpp")
add_custom_command(OUTPUT "${VIEWER_HTML_SOURCE}"
   COMMAND "${CMAKE_COMMAND}" -DINPUT=${VIEWER_HTML} -DOUTPUT=${VIEWER_HTML_SOURCE} -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake"
   DEPENDS "${VIEWER_HTML}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake"
   COMMENT "Embedding the Viewer interface")

set(VIEWER_CORE_SOURCES
   src/Host.cpp src/Host.h src/Nvram.cpp src/Nvram.h src/Scores.cpp src/Scores.h src/Server.cpp src/Server.h src/Update.cpp src/Update.h
   ../src/FileHashes.cpp)
add_library(ScoreTrackerViewerCore STATIC ${VIEWER_CORE_SOURCES})
target_include_directories(ScoreTrackerViewerCore PUBLIC src ../src ../third-party/include "${VIEWER_DEPS}/include")
target_link_libraries(ScoreTrackerViewerCore PUBLIC ScoreTrackerSync Threads::Threads)
if(WIN32)
   target_compile_definitions(ScoreTrackerViewerCore PUBLIC _WIN32_WINNT=0x0A00 NOMINMAX)
   target_link_libraries(ScoreTrackerViewerCore PUBLIC ws2_32 crypt32)
endif()

if(APPLE)
   set(VIEWER_PLATFORM src/Platform_mac.mm)
elseif(WIN32)
   set(VIEWER_PLATFORM src/Platform_win.cpp)
else()
   set(VIEWER_PLATFORM src/Platform_linux.cpp)
endif()
add_executable(ScoreTrackerViewer WIN32 MACOSX_BUNDLE src/main.cpp src/Platform.h ${VIEWER_PLATFORM} "${VIEWER_HTML_SOURCE}")
target_link_libraries(ScoreTrackerViewer PRIVATE ScoreTrackerViewerCore)
target_compile_definitions(ScoreTrackerViewer PRIVATE SCORETRACKER_VERSION="${SCORETRACKER_VERSION}")
if(APPLE OR WIN32)
   set_target_properties(ScoreTrackerViewer PROPERTIES OUTPUT_NAME ScoreTracker)
else()
   set_target_properties(ScoreTrackerViewer PROPERTIES OUTPUT_NAME scoretracker-viewer)
endif()
if(APPLE)
   set_source_files_properties(src/Platform_mac.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
   target_link_libraries(ScoreTrackerViewer PRIVATE "-framework Cocoa" "-framework WebKit")
   set_source_files_properties(icons/icon.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
   target_sources(ScoreTrackerViewer PRIVATE icons/icon.icns)
   set_target_properties(ScoreTrackerViewer PROPERTIES MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/Info.plist")
   configure_file(Info.plist.in "${CMAKE_CURRENT_BINARY_DIR}/Info.plist" @ONLY)
elseif(WIN32)
   target_link_libraries(ScoreTrackerViewer PRIVATE advapi32 ole32 shell32 shlwapi user32 version)
   if(MINGW)
      target_link_options(ScoreTrackerViewer PRIVATE -static -static-libgcc -static-libstdc++)
   endif()
else()
   find_package(PkgConfig REQUIRED)
   pkg_check_modules(WEBKIT REQUIRED IMPORTED_TARGET gtk+-3.0 webkit2gtk-4.1)
   target_link_libraries(ScoreTrackerViewer PRIVATE PkgConfig::WEBKIT ${CMAKE_DL_LIBS})
endif()

# scripts/package.py puts this folder in the plugin's, as viewer/: ScoreTracker.app on macOS, else the executable.
set(VIEWER_STAGE "${CMAKE_BINARY_DIR}/scoretracker-viewer")
if(APPLE)
   set(VIEWER_APP "${VIEWER_STAGE}/ScoreTracker.app")
   set(VIEWER_LICENSES "${VIEWER_APP}/Contents/Resources/licenses")
else()
   set(VIEWER_APP "${VIEWER_STAGE}")
   set(VIEWER_LICENSES "${VIEWER_APP}/licenses")
endif()
add_custom_command(TARGET ScoreTrackerViewer POST_BUILD
   COMMAND "${CMAKE_COMMAND}" -E rm -rf "${VIEWER_STAGE}"
   COMMAND "${CMAKE_COMMAND}" -E make_directory "${VIEWER_STAGE}")
if(APPLE)
   add_custom_command(TARGET ScoreTrackerViewer POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E copy_directory "$<TARGET_BUNDLE_DIR:ScoreTrackerViewer>" "${VIEWER_APP}")
else()
   add_custom_command(TARGET ScoreTrackerViewer POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:ScoreTrackerViewer>" "${VIEWER_APP}/")
endif()
if(UNIX AND NOT APPLE)
   # For the applications menu.
   add_custom_command(TARGET ScoreTrackerViewer POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/icons/icon.png" "${VIEWER_STAGE}/")
endif()
add_custom_command(TARGET ScoreTrackerViewer POST_BUILD
   COMMAND "${CMAKE_COMMAND}" -E make_directory "${VIEWER_LICENSES}"
   COMMAND "${CMAKE_COMMAND}" -E copy_directory "${VIEWER_DEPS}/licenses" "${VIEWER_LICENSES}"
   COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/../third-party/picosha2/LICENSE" "${VIEWER_LICENSES}/PicoSHA2.txt"
   COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/../LICENSE" "${VIEWER_LICENSES}/ScoreTracker.txt"
   COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/../third-party/include/nlohmann/json.hpp" "${VIEWER_LICENSES}/nlohmann-json.hpp")

if(BUILD_TESTING)
   add_executable(viewer-tests tests/viewer.cpp)
   target_link_libraries(viewer-tests PRIVATE ScoreTrackerViewerCore)
   add_test(NAME viewer-core COMMAND viewer-tests "${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures/scores.json")
endif()
