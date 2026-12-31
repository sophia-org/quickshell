add_executable(sophiatargets targets.cpp)
target_link_libraries(sophiatargets PRIVATE Qt::Quick Qt::Test quickshell-sophia)
add_test(NAME sophiatargets WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" COMMAND $<TARGET_FILE:sophiatargets>)

add_executable(sophiapanel panel.cpp)
target_link_libraries(sophiapanel PRIVATE Qt::Quick Qt::Test quickshell-sophia quickshell-window quickshell-core quickshell-ui quickshell-io)
add_test(NAME sophiapanel WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" COMMAND $<TARGET_FILE:sophiapanel>)

add_executable(sophiaservices services.cpp)
target_link_libraries(sophiaservices PRIVATE Qt::Qml Qt::Test ${SOPHIA_SDK} quickshell-service-sophia)
add_test(NAME sophiaservices WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" COMMAND $<TARGET_FILE:sophiaservices>)

add_executable(sophiabar bar.cpp)
target_link_libraries(sophiabar PRIVATE Qt::Quick Qt::Test quickshell-sophia quickshell-service-sophia quickshell-window quickshell-core quickshell-ui quickshell-io)
add_test(NAME sophiabar WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" COMMAND $<TARGET_FILE:sophiabar>)

add_executable(sophiasession session.c ../login.c)
target_link_libraries(sophiasession PRIVATE ${SOPHIA_SDK})
add_test(NAME sophiasession WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" COMMAND $<TARGET_FILE:sophiasession>)

add_executable(sophialauncherwindow launcher_window.cpp)
target_link_libraries(sophialauncherwindow PRIVATE Qt::Quick Qt::Test quickshell-sophia quickshell-service-sophia quickshell-window quickshell-core quickshell-ui quickshell-io)
add_test(NAME sophialauncherwindow WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" COMMAND $<TARGET_FILE:sophialauncherwindow>)

if (SOPHIA_TEST_SDK)
	# It uses the SDK's own peer for its tests.
	add_executable(sophialauncher launcher.c)
	target_include_directories(sophialauncher SYSTEM PRIVATE "${SOPHIA_TEST_SDK}/src")
	target_link_libraries(sophialauncher PRIVATE ${SOPHIA_SDK})
	add_test(NAME sophialauncher WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" COMMAND $<TARGET_FILE:sophialauncher>)
endif()
