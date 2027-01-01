# The C SDK: github.com/sophia-org/sophia-desktop-sdk-c. The trial of dragging
# and scrolling needs a private profile of it, which is never installed. So with
# its source here, the SDK is built from that instead, for every role: the
# profile changes a struct that they share.
set(SOPHIA_POINTER_SDK "" CACHE PATH "Source of a Sophia C SDK with shell revision 20, for a Session that offers it")
set(SOPHIA_TEST_SDK "" CACHE PATH "Source of the Sophia C SDK in use, whose test peer the launcher's test needs")

if (SOPHIA_POINTER_SDK)
	set(sdk_source "${SOPHIA_POINTER_SDK}")
	find_program(SOPHIA_MAKE NAMES gmake make REQUIRED)
	set(sdk_build "${CMAKE_CURRENT_BINARY_DIR}/sdk")
	set(sdk_libraries "${sdk_build}/libsophia-desktop.a" "${sdk_build}/libsophia-9p.a")
	add_custom_command(
		OUTPUT ${sdk_libraries}
		COMMAND "${SOPHIA_MAKE}" -C "${sdk_source}" TARGET_POINTER=1 "CC=${CMAKE_C_COMPILER}"
			"BUILD=${sdk_build}" ${sdk_libraries}
		VERBATIM
	)
	add_custom_target(sophia-sdk-build DEPENDS ${sdk_libraries})
	add_library(sophia-sdk INTERFACE)
	add_dependencies(sophia-sdk sophia-sdk-build)
	target_include_directories(sophia-sdk SYSTEM INTERFACE "${sdk_source}/src")
	target_compile_definitions(sophia-sdk INTERFACE SOPHIA_TARGET_POINTER)
	target_link_libraries(sophia-sdk INTERFACE ${sdk_libraries})
	set(SOPHIA_SDK sophia-sdk)
else()
	pkg_check_modules(sophia-desktop REQUIRED IMPORTED_TARGET sophia-desktop)
	set(SOPHIA_SDK PkgConfig::sophia-desktop)
endif()

qt_add_library(quickshell-sophia STATIC
	targets.cpp
	painter.cpp
	panel_window.cpp
	popup_window.cpp
	connection.cpp
	screen.cpp
	session.c
	outputs.c
	login.c
	launcher.c
	launcher_connection.cpp
	launcher_window.cpp
)
target_link_libraries(quickshell-sophia PRIVATE ${SOPHIA_SDK})

add_subdirectory(services)
target_link_libraries(quickshell-sophia PRIVATE quickshell-service-sophia)

add_library(quickshell-sophia-init OBJECT init.cpp)

target_link_libraries(quickshell-sophia PRIVATE Qt::Core Qt::Gui Qt::GuiPrivate Qt::Quick Qt::Qml quickshell-window quickshell-core)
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
