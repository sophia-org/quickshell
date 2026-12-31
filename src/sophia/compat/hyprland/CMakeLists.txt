qt_add_library(quickshell-sophia-hyprland STATIC hyprland.cpp)

qt_add_qml_module(quickshell-sophia-hyprland
	URI Quickshell.Hyprland
	VERSION 0.1
	DEPENDENCIES QtQuick
)

install_qml_module(quickshell-sophia-hyprland)

target_link_libraries(quickshell-sophia-hyprland PRIVATE Qt::Quick quickshell-window)
target_link_libraries(quickshell PRIVATE quickshell-sophia-hyprlandplugin)
