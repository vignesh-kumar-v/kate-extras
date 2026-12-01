add_library(kateoverleafplugin MODULE
    overleafplugin.cpp
    gitsync.cpp
    overleaf.qrc
)

target_compile_definitions(kateoverleafplugin PRIVATE TRANSLATION_DOMAIN="kateoverleaf")

target_link_libraries(kateoverleafplugin PRIVATE
    Qt6::Widgets
    KF6::TextEditor
    KF6::CoreAddons
    KF6::ConfigCore
)

kate_extras_plugin(kateoverleafplugin)

install(TARGETS kateoverleafplugin DESTINATION ${KDE_INSTALL_PLUGINDIR}/kf6/ktexteditor)
# the same logo under a theme name, for Kate's plugin list (Settings → Plugins)
install(FILES icons/overleaf.svg DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/apps RENAME kate-overleaf.svg)
