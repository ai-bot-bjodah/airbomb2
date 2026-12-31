cmake_minimum_required(VERSION 3.20)
project(airbomb2 LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_compile_options(-Wall -Wextra -Wpedantic -Wshadow)

option(AIRBOMB_SANITIZE "Build with address and undefined behaviour sanitizers" OFF)
if(AIRBOMB_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

add_library(sim STATIC src/sim/ship.cpp src/sim/rock.cpp src/sim/world.cpp src/sim/bot.cpp src/sim/match.cpp)
target_include_directories(sim PUBLIC src)

add_library(net STATIC src/net/messages.cpp src/net/snapshot.cpp src/net/remote.cpp)
target_link_libraries(net PUBLIC sim)

add_library(audio STATIC src/audio/synth.cpp src/audio/tracks.cpp src/audio/soundstage.cpp)
target_link_libraries(audio PUBLIC sim)

set(font_cpp ${CMAKE_CURRENT_BINARY_DIR}/font.cpp)
set(font_ttf ${CMAKE_SOURCE_DIR}/third_party/rajdhani/Rajdhani-SemiBold.ttf)
add_custom_command(OUTPUT ${font_cpp}
  COMMAND ${CMAKE_COMMAND} -DIN=${font_ttf} -DOUT=${font_cpp} -DNAME=rajdhani_ttf -P ${CMAKE_SOURCE_DIR}/cmake/embed.cmake
  DEPENDS ${font_ttf} ${CMAKE_SOURCE_DIR}/cmake/embed.cmake)
add_executable(airbomb2 src/client/main.cpp src/client/scene.cpp src/client/settings.cpp src/client/pads.cpp
               src/client/online.cpp src/client/link.cpp
               src/render/gl.cpp src/render/cascades.cpp src/render/atlas.cpp src/render/renderer.cpp ${font_cpp})
target_include_directories(airbomb2 SYSTEM PRIVATE third_party/stb)
target_link_libraries(airbomb2 PRIVATE sim net audio)

if(EMSCRIPTEN)
  target_compile_options(airbomb2 PRIVATE -sUSE_SDL=2)
  target_link_options(airbomb2 PRIVATE -sUSE_SDL=2 -sALLOW_MEMORY_GROWTH=1 -sENVIRONMENT=web -lwebsocket.js
                      -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
                      --shell-file ${CMAKE_SOURCE_DIR}/web/shell.html)
  set_target_properties(airbomb2 PROPERTIES OUTPUT_NAME index SUFFIX .html
                        LINK_DEPENDS ${CMAKE_SOURCE_DIR}/web/shell.html)
  return()
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
target_link_libraries(airbomb2 PRIVATE PkgConfig::SDL2)

add_executable(balance tools/balance.cpp)
target_link_libraries(balance PRIVATE sim)
add_executable(render_audio tools/render_audio.cpp)
target_link_libraries(render_audio PRIVATE audio)

find_package(Boost 1.80 CONFIG QUIET)
if(Boost_FOUND)
  find_package(Threads REQUIRED)
  target_link_libraries(airbomb2 PRIVATE Boost::headers Threads::Threads)
  target_compile_definitions(airbomb2 PRIVATE AIRBOMB_ONLINE)
  find_package(OpenSSL QUIET)
  if(OpenSSL_FOUND) # to join servers behind https
    target_link_libraries(airbomb2 PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    target_compile_definitions(airbomb2 PRIVATE AIRBOMB_TLS)
  endif()
  add_executable(airbomb2-server src/server/main.cpp src/server/hub.cpp)
  target_link_libraries(airbomb2-server PRIVATE net Boost::headers Threads::Threads)
else()
  message(STATUS "Boost not found (set Boost_ROOT): no airbomb2-server, and no online play in airbomb2")
endif()

enable_testing()
add_executable(light_check tools/light_check.cpp src/render/cascades.cpp src/render/gl.cpp)
target_link_libraries(light_check PRIVATE sim PkgConfig::SDL2)
add_test(NAME light_check COMMAND light_check)
set_tests_properties(light_check PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT SDL_VIDEODRIVER=offscreen)
add_executable(pads_tests tests/pads_tests.cpp src/client/pads.cpp)
target_link_libraries(pads_tests PRIVATE sim PkgConfig::SDL2)
add_test(NAME pads_tests COMMAND pads_tests)
set_tests_properties(pads_tests PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT SDL_VIDEODRIVER=dummy)
add_executable(sim_tests tests/sim_tests.cpp)
target_link_libraries(sim_tests PRIVATE sim)
add_test(NAME sim_tests COMMAND sim_tests)
add_executable(net_tests tests/net_tests.cpp src/server/hub.cpp)
target_link_libraries(net_tests PRIVATE net)
foreach(part lobby lines specials returning match garbage flooding load)
  add_test(NAME net_${part} COMMAND net_tests ${part})
endforeach()
add_test(NAME audio_checks COMMAND render_audio --check)
add_test(NAME balance_gates COMMAND balance --gates)
