qt_add_library(quickshell-sophia-wayland STATIC layershell.cpp)

qt_add_qml_module(quickshell-sophia-wayland
	URI Quickshell.Wayland
	VERSION 0.1
	DEPENDENCIES QtQuick
)

qs_add_module_deps_light(quickshell-sophia-wayland quickshell-core quickshell-window)
install_qml_module(quickshell-sophia-wayland)

target_link_libraries(quickshell-sophia-wayland PRIVATE Qt::Quick)
target_link_libraries(quickshell PRIVATE quickshell-sophia-waylandplugin)
