qt_add_library(quickshell-service-sophia STATIC
	client.cpp
	qml.cpp
)

qt_add_qml_module(quickshell-service-sophia
	URI Quickshell.Services.Sophia
	VERSION 0.1
	DEPENDENCIES QtQml
)

install_qml_module(quickshell-service-sophia)

target_link_libraries(quickshell-service-sophia PRIVATE Qt::Core Qt::Qml PkgConfig::sophia-desktop)
target_link_libraries(quickshell PRIVATE quickshell-service-sophiaplugin)
