cmake_minimum_required(VERSION 3.21)
project(rinse VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB rinse_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM rinse_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(rinse_core STATIC ${rinse_sources})
target_include_directories(rinse_core PUBLIC src)
target_link_libraries(rinse_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(rinse_core PUBLIC -Wall -Wextra)
target_compile_definitions(rinse_core PUBLIC RINSE_VERSION="${PROJECT_VERSION}")

add_executable(rinse src/main.cpp src/resources.qrc)
target_link_libraries(rinse PRIVATE rinse_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(rinse_tests tests/rinse_tests.cpp src/resources.qrc)
target_link_libraries(rinse_tests PRIVATE rinse_core Qt6::Test)
add_test(NAME rinse_tests COMMAND rinse_tests)
set_tests_properties(rinse_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS rinse RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/rinse.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/rinse.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/rinse)
