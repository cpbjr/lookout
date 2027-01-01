cmake_minimum_required(VERSION 3.21)
project(lookout VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus WebSockets Svg Multimedia Sql Test)
# The keyring, through the Secret Service (gnome-keyring on Omarchy).
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1)
# Bot Screen's VNC client inflates Tight's zlib streams.
find_package(ZLIB REQUIRED)
find_package(OpenSSL REQUIRED COMPONENTS Crypto) # lookout-host's encrypted backups
# GPT-Live talks to OpenAI over WebRTC (Arch's libdatachannel), with the voice in Opus (Arch's opus).
find_package(LibDataChannel REQUIRED)
pkg_check_modules(OPUS REQUIRED IMPORTED_TARGET opus)
# The live voices' echo cancellation (Arch's speexdsp).
pkg_check_modules(SPEEXDSP REQUIRED IMPORTED_TARGET speexdsp)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB lookout_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM lookout_sources ${CMAKE_SOURCE_DIR}/src/main.cpp ${CMAKE_SOURCE_DIR}/src/secretstore.cpp ${CMAKE_SOURCE_DIR}/src/secretstore.h
     ${CMAKE_SOURCE_DIR}/src/jobs.cpp ${CMAKE_SOURCE_DIR}/src/jobs.h)
# The keyring, shared with lookout-host, which keeps its password and the Bots' keys there too.
add_library(lookout_secrets STATIC src/secretstore.cpp src/secretstore.h)
target_include_directories(lookout_secrets PUBLIC src)
target_link_libraries(lookout_secrets PUBLIC Qt6::Core PkgConfig::LIBSECRET)
# Schedules, shared with lookout-host, which reads the same cron lines.
add_library(lookout_jobs STATIC src/jobs.cpp src/jobs.h)
target_include_directories(lookout_jobs PUBLIC src)
target_link_libraries(lookout_jobs PUBLIC Qt6::Core)
add_library(lookout_core STATIC ${lookout_sources})
target_include_directories(lookout_core PUBLIC src)
# sherpa-onnx's C API, for the speech model Settings › Voice downloads (the library itself is loaded then, not linked).
target_include_directories(lookout_core PRIVATE third_party/sherpa-onnx)
target_link_libraries(lookout_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus Qt6::WebSockets Qt6::Svg Qt6::Multimedia
  PkgConfig::LIBSECRET ZLIB::ZLIB LibDataChannel::LibDataChannel PkgConfig::OPUS PkgConfig::SPEEXDSP ${CMAKE_DL_LIBS} lookout_secrets lookout_jobs)
target_compile_options(lookout_core PUBLIC -Wall -Wextra)

# Highlighted code in replies, with KDE's syntax highlighting (Arch's syntax-highlighting package).
# Without it code still shows, on its panel, in one colour; CI requires it so it can't go missing.
option(LOOKOUT_REQUIRE_HIGHLIGHTING "Fail without KDE's syntax highlighting" OFF)
if(LOOKOUT_REQUIRE_HIGHLIGHTING)
  find_package(KF6SyntaxHighlighting REQUIRED)
else()
  find_package(KF6SyntaxHighlighting QUIET)
endif()
if(KF6SyntaxHighlighting_FOUND)
  target_link_libraries(lookout_core PUBLIC KF6::SyntaxHighlighting)
  target_compile_definitions(lookout_core PUBLIC LOOKOUT_HIGHLIGHTING)
endif()

add_executable(lookout src/main.cpp src/resources.qrc)
target_link_libraries(lookout PRIVATE lookout_core)

# Bots on this computer (docs/own-bots.md): lookout-host, which answers Lookout as a gateway does, on 127.0.0.1 only.
file(GLOB lookout_host_sources CONFIGURE_DEPENDS host/*.cpp host/*.h)
list(REMOVE_ITEM lookout_host_sources ${CMAKE_SOURCE_DIR}/host/main.cpp)
add_library(lookout_host_core STATIC ${lookout_host_sources})
target_include_directories(lookout_host_core PUBLIC host)
target_link_libraries(lookout_host_core PUBLIC Qt6::Core Qt6::Network Qt6::Sql lookout_secrets lookout_jobs OpenSSL::Crypto)
target_compile_options(lookout_host_core PUBLIC -Wall -Wextra)
add_executable(lookout-host host/main.cpp)
target_link_libraries(lookout-host PRIVATE lookout_host_core)

# The tests load the real Main.qml, so they carry the resources too.
# A package build leaves them out (-DLOOKOUT_TESTS=OFF).
option(LOOKOUT_TESTS "Build the tests" ON)
if(LOOKOUT_TESTS)
  enable_testing()
  add_executable(lookout_tests tests/lookout_tests.cpp src/resources.qrc)
  target_link_libraries(lookout_tests PRIVATE lookout_core lookout_host_core Qt6::Test)
  add_test(NAME lookout_tests COMMAND lookout_tests)
  set_tests_properties(lookout_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen TIMEOUT 900)
endif()

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS lookout lookout-host RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/lookout.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/lookout.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE NOTICE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/lookout)
# Keeps Lookout connected in the background, so approvals reach you as notifications. The unit runs
# the binary under the prefix it is installed to, which `cmake --install --prefix` picks after
# configure time, so the unit is written during the install rather than before it. Its destination is
# one systemd reads user units from at any prefix, ~/.local/share/systemd/user included.
install(CODE "
  set(LOOKOUT_BINDIR \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}\")
  configure_file(\"${CMAKE_SOURCE_DIR}/share/lookout.service.in\" \"${CMAKE_BINARY_DIR}/lookout.service\" @ONLY)
  configure_file(\"${CMAKE_SOURCE_DIR}/share/lookout-host.service.in\" \"${CMAKE_BINARY_DIR}/lookout-host.service\" @ONLY)
  message(STATUS \"Lookout's user unit runs \${LOOKOUT_BINDIR}/lookout\")
")
install(FILES ${CMAKE_BINARY_DIR}/lookout.service ${CMAKE_BINARY_DIR}/lookout-host.service DESTINATION ${CMAKE_INSTALL_DATADIR}/systemd/user)
# The bar widget, which `lookout setup` puts in ~/.config/omarchy/plugins and on the bar.
install(DIRECTORY share/omarchy-plugin/lookout.bar DESTINATION ${CMAKE_INSTALL_DATADIR}/lookout/omarchy-plugin)
