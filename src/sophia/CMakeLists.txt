qt_add_library(quickshell-sophia STATIC
	targets.cpp
	panel_window.cpp
)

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
