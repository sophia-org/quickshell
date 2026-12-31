qt_add_library(quickshell-sophia STATIC
	targets.cpp
)

target_link_libraries(quickshell-sophia PRIVATE Qt::Core Qt::Gui Qt::Quick)

if (BUILD_TESTING)
	add_subdirectory(test)
endif()
