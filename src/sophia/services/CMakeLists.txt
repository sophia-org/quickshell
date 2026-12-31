qt_add_library(quickshell-service-sophia STATIC
	client.cpp
	launcher.cpp
	pointer.cpp
	qml.cpp
	workspaces.cpp
)

qt_add_qml_module(quickshell-service-sophia
	URI Quickshell.Services.Sophia
	VERSION 0.1
	DEPENDENCIES QtQml
)

install_qml_module(quickshell-service-sophia)

target_link_libraries(quickshell-service-sophia PRIVATE Qt::Core Qt::Qml Qt::Quick ${SOPHIA_SDK})
target_link_libraries(quickshell PRIVATE quickshell-service-sophiaplugin)
