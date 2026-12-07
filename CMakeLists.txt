cmake_minimum_required(VERSION 3.21)
project(ThermalViewer VERSION 1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Homebrew locations on this Mac
list(APPEND CMAKE_PREFIX_PATH /usr/local/opt/qtbase /usr/local/opt/opencv)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs dnn)
find_package(PkgConfig REQUIRED)
pkg_check_modules(UVC REQUIRED IMPORTED_TARGET libuvc)

set(APP_ICON ${CMAKE_SOURCE_DIR}/packaging/AppIcon.icns)
set(APP_MODEL ${CMAKE_SOURCE_DIR}/models/realesr-general-x4v3.onnx ${CMAKE_SOURCE_DIR}/models/README.txt)
set_source_files_properties(${APP_ICON} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
set_source_files_properties(${APP_MODEL} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/models)
file(GLOB APP_HELP ${CMAKE_SOURCE_DIR}/docs/help/*.html)   # File > Thermal Viewer Help
set_source_files_properties(${APP_HELP} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/help)

add_executable(thermal_viewer MACOSX_BUNDLE ${APP_ICON} ${APP_MODEL} ${APP_HELP}
  src/main.cpp
  src/mainwindow.cpp src/mainwindow.h
  src/imageview.cpp src/imageview.h
  src/render.cpp src/render.h
  src/camera.cpp src/camera.h
  src/upscaler.cpp src/upscaler.h
  src/helpwindow.cpp src/helpwindow.h
  hik_proto.h)
target_include_directories(thermal_viewer PRIVATE ${OpenCV_INCLUDE_DIRS})
target_link_libraries(thermal_viewer PRIVATE Qt6::Widgets ${OpenCV_LIBS} PkgConfig::UVC)
target_compile_options(thermal_viewer PRIVATE -Wall)

set_target_properties(thermal_viewer PROPERTIES
  OUTPUT_NAME "Thermal Viewer"
  MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/packaging/Info.plist.in
  MACOSX_BUNDLE_GUI_IDENTIFIER org.thermalviewer.ThermalViewer
  MACOSX_BUNDLE_EXECUTABLE_NAME "Thermal Viewer"
  MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
  MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION})
