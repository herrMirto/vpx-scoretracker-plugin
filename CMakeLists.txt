cmake_minimum_required(VERSION 3.24)
if(CMAKE_HOST_APPLE)
   set(CMAKE_OSX_DEPLOYMENT_TARGET 14.0 CACHE STRING "")
endif()
file(STRINGS VERSION SCORETRACKER_VERSION LIMIT_COUNT 1)
project(scoretracker_vpx_plugin VERSION "${SCORETRACKER_VERSION}" LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
   add_compile_options(/utf-8)
endif()
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third-party/include/plugins/VPXPlugin.h")
   message(FATAL_ERROR "VPX SDK missing; run scripts/stage-sdk.sh first")
endif()
# Online Sync, shared by the plugin and the Viewer, uses each system's own network library.
if(APPLE)
   enable_language(OBJCXX)
   set(HTTP_SOURCE src/Http_mac.mm)
elseif(WIN32)
   set(HTTP_SOURCE src/Http_win.cpp)
else()
   set(HTTP_SOURCE src/Http_linux.cpp)
endif()
add_library(ScoreTrackerSync STATIC src/OnlineSync.cpp src/OnlineSync.h src/Competition.cpp src/Competition.h src/Http.h ${HTTP_SOURCE}
   src/GameRecord.cpp src/HistoryFile.cpp)
set_target_properties(ScoreTrackerSync PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(ScoreTrackerSync PRIVATE src third-party/include)
if(APPLE)
   set_source_files_properties(src/Http_mac.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
   target_link_libraries(ScoreTrackerSync PUBLIC "-framework Foundation")
elseif(WIN32)
   target_link_libraries(ScoreTrackerSync PUBLIC winhttp)
   if(MSVC)
      set_target_properties(ScoreTrackerSync PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
   endif()
else()
   target_link_libraries(ScoreTrackerSync PUBLIC ${CMAKE_DL_LIBS})
endif()
add_library(ScoreTrackerPlugin MODULE
   src/ScoreTrackerPlugin.cpp src/common.h
   src/GameRecord.h src/HistoryFile.h
   src/ScriptRecorder.cpp src/ScriptRecorder.h
   src/DisplayPhoto.cpp src/DisplayPhoto.h
   src/ScoresFileWriter.cpp src/ScoresFileWriter.h
   src/PinMameCapture.cpp src/PinMameCapture.h
   src/NotificationOverlay.cpp src/NotificationOverlay.h
   src/FileHashes.cpp src/FileHashes.h)
set_target_properties(ScoreTrackerPlugin PROPERTIES PREFIX "" OUTPUT_NAME plugin-scoretracker SKIP_BUILD_RPATH ON)
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
   set_target_properties(ScoreTrackerPlugin PROPERTIES OUTPUT_NAME plugin-scoretracker64)
elseif(APPLE)
   set_target_properties(ScoreTrackerPlugin PROPERTIES SUFFIX .dylib)
endif()
find_package(Threads REQUIRED)
target_link_libraries(ScoreTrackerPlugin PRIVATE ScoreTrackerSync Threads::Threads)
target_include_directories(ScoreTrackerPlugin PRIVATE src third-party/include)
target_compile_definitions(ScoreTrackerPlugin PRIVATE SCORETRACKER_VERSION="${SCORETRACKER_VERSION}")
if(CMAKE_DL_LIBS)
   target_link_libraries(ScoreTrackerPlugin PRIVATE ${CMAKE_DL_LIBS})
endif()
if(WIN32)
   if(MSVC)
      set_target_properties(ScoreTrackerPlugin PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
   elseif(MINGW)
      target_link_options(ScoreTrackerPlugin PRIVATE -static-libgcc -static-libstdc++)
   endif()
endif()
# build/scoretracker is the folder that goes into VPX's plugins folder.
set(STAGE_DIR "${CMAKE_BINARY_DIR}/scoretracker")
add_custom_command(TARGET ScoreTrackerPlugin POST_BUILD
   COMMAND "${CMAKE_COMMAND}" -E rm -rf "${STAGE_DIR}"
   COMMAND "${CMAKE_COMMAND}" -E make_directory "${STAGE_DIR}/licenses"
   COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:ScoreTrackerPlugin>" "${STAGE_DIR}/"
   COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin.cfg" "${STAGE_DIR}/plugin.cfg"
   COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/INSTALL.txt" "${STAGE_DIR}/README.txt"
   COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" "${STAGE_DIR}/licenses/ScoreTracker.txt"
   COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/third-party/picosha2/LICENSE" "${STAGE_DIR}/licenses/PicoSHA2.txt"
   COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/third-party/include/nlohmann/json.hpp" "${STAGE_DIR}/licenses/nlohmann-json.hpp")

include(CTest)
option(SCORETRACKER_BUILD_VIEWER "Build the Viewer (needs viewer/stage-dependencies.sh and companion/dist)" OFF)
if(BUILD_TESTING)
   add_executable(capture-tests tests/capture.cpp src/GameRecord.cpp src/ScoresFileWriter.cpp src/HistoryFile.cpp src/ScriptRecorder.cpp src/PinMameCapture.cpp src/FileHashes.cpp src/DisplayPhoto.cpp)
   target_include_directories(capture-tests PRIVATE src third-party/include)
   target_link_libraries(capture-tests PRIVATE Threads::Threads)
   add_test(NAME capture-and-storage COMMAND capture-tests "${CMAKE_CURRENT_BINARY_DIR}/test-history")
   if(UNIX)
      add_executable(host-compatibility tests/compatibility.cpp)
      target_include_directories(host-compatibility PRIVATE third-party/include)
      target_link_libraries(host-compatibility PRIVATE ${CMAKE_DL_LIBS})
      add_test(NAME plugin-host COMMAND host-compatibility "$<TARGET_FILE:ScoreTrackerPlugin>" "${CMAKE_CURRENT_BINARY_DIR}/host-history")
   endif()
endif()

if(SCORETRACKER_BUILD_VIEWER)
   add_subdirectory(viewer)
endif()
