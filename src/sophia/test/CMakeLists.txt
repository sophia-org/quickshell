add_executable(sophiatargets targets.cpp)
target_link_libraries(sophiatargets PRIVATE Qt::Quick Qt::Test quickshell-sophia)
add_test(NAME sophiatargets WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" COMMAND $<TARGET_FILE:sophiatargets>)

add_executable(sophiapanel panel.cpp)
target_link_libraries(sophiapanel PRIVATE Qt::Quick Qt::Test quickshell-sophia quickshell-window quickshell-core quickshell-ui quickshell-io)
add_test(NAME sophiapanel WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" COMMAND $<TARGET_FILE:sophiapanel>)
