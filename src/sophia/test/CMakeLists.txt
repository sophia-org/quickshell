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

add_executable(sophiasession session.c ../login.c ../outputs.c)
target_link_libraries(sophiasession PRIVATE ${SOPHIA_SDK})
add_test(NAME sophiasession WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" COMMAND $<TARGET_FILE:sophiasession>)

add_executable(sophialauncherwindow launcher_window.cpp)
target_link_libraries(sophialauncherwindow PRIVATE Qt::Quick Qt::Test quickshell-sophia quickshell-service-sophia quickshell-window quickshell-core quickshell-ui quickshell-io)
add_test(NAME sophialauncherwindow WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" COMMAND $<TARGET_FILE:sophialauncherwindow>)

# Only an SDK with the trial of a bar on each output can be asked for one.
find_file(SOPHIA_OUTPUT_BAR sophia_shell_output_bar.h PATHS ${sophia-desktop_INCLUDE_DIRS} NO_DEFAULT_PATH NO_CACHE)

if (SOPHIA_TEST_SDK)
	# It uses the SDK's own peer for its tests.
	add_executable(sophialauncher launcher.c)
	target_include_directories(sophialauncher SYSTEM PRIVATE "${SOPHIA_TEST_SDK}/src")
	target_link_libraries(sophialauncher PRIVATE ${SOPHIA_SDK})
	if (SOPHIA_OUTPUT_BAR)
		# The peer is the SDK's own source, which needs the setting of its build.
		target_compile_definitions(sophialauncher PRIVATE SOPHIA_OUTPUT_BAR)
	endif()
	add_test(NAME sophialauncher WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" COMMAND $<TARGET_FILE:sophialauncher>)
endif()

if (SOPHIA_OUTPUT_BAR)
	add_executable(sophiaoutputs outputs.cpp)
	target_link_libraries(sophiaoutputs PRIVATE Qt::Quick Qt::Test quickshell-sophia quickshell-service-sophia quickshell-window quickshell-core quickshell-ui quickshell-io)
	add_test(NAME sophiaoutputs WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" COMMAND $<TARGET_FILE:sophiaoutputs>)

	if (SOPHIA_TEST_SDK)
		# The SDK's own sources need this. outputs.c has only what is installed.
		add_library(sophiaoutputsdriver OBJECT ../outputs.c)
		target_link_libraries(sophiaoutputsdriver PRIVATE ${SOPHIA_SDK})
		add_executable(sophiaoutputssession outputs_session.c)
		target_compile_definitions(sophiaoutputssession PRIVATE SOPHIA_OUTPUT_BAR)
		target_compile_options(sophiaoutputssession PRIVATE -UNDEBUG -Wno-unused-function)
		target_include_directories(sophiaoutputssession BEFORE PRIVATE "${SOPHIA_TEST_SDK}/src" "${SOPHIA_TEST_SDK}/src/output_bar")
		target_link_libraries(sophiaoutputssession PRIVATE sophiaoutputsdriver ${SOPHIA_SDK})
		add_test(NAME sophiaoutputssession WORKING_DIRECTORY "${SOPHIA_TEST_SDK}" COMMAND $<TARGET_FILE:sophiaoutputssession>)
	endif()
endif()
