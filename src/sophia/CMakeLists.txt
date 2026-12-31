# The C SDK: github.com/sophia-org/sophia-desktop-sdk-c, installed.
pkg_check_modules(sophia-desktop REQUIRED IMPORTED_TARGET sophia-desktop)

qt_add_library(quickshell-sophia STATIC
	targets.cpp
	painter.cpp
	panel_window.cpp
	popup_window.cpp
	connection.cpp
	session.c
)
target_link_libraries(quickshell-sophia PRIVATE PkgConfig::sophia-desktop)

add_subdirectory(services)
target_link_libraries(quickshell-sophia PRIVATE quickshell-service-sophia)

add_library(quickshell-sophia-init OBJECT init.cpp)

target_link_libraries(quickshell-sophia PRIVATE Qt::Core Qt::Gui Qt::Quick Qt::Qml quickshell-window quickshell-core)
target_link_libraries(quickshell-sophia-init PRIVATE Qt::Quick Qt::Qml)

# Stand-ins for modules this build leaves out, so that a shell written for
# them still loads.
if (NOT WAYLAND)
	add_subdirectory(compat/wayland)
endif()
# The Hyprland module is part of the Wayland one.
if (NOT WAYLAND OR NOT HYPRLAND)
	add_subdirectory(compat/hyprland)
endif()

target_link_libraries(quickshell PRIVATE quickshell-sophia quickshell-sophia-init)

if (BUILD_TESTING)
	add_subdirectory(test)
endif()
