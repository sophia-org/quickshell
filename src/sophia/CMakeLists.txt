qt_add_library(quickshell-sophia STATIC
	targets.cpp
	panel_window.cpp
)

add_library(quickshell-sophia-init OBJECT init.cpp)

target_link_libraries(quickshell-sophia PRIVATE Qt::Core Qt::Gui Qt::Quick Qt::Qml quickshell-window quickshell-core)
target_link_libraries(quickshell-sophia-init PRIVATE Qt::Quick Qt::Qml)

target_link_libraries(quickshell PRIVATE quickshell-sophia quickshell-sophia-init)

if (BUILD_TESTING)
	add_subdirectory(test)
endif()
