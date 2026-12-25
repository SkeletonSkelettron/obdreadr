cmake_minimum_required(VERSION 3.21)

project(obdreadr VERSION 1.4.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Android version code; CI passes the run number so each build can update the last.
set(OBD_VERSION_CODE 1 CACHE STRING "Android versionCode")

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2)
find_package(Qt6 6.8 QUIET OPTIONAL_COMPONENTS Bluetooth Positioning)

if(ANDROID AND NOT TARGET Qt6::Bluetooth)
    message(FATAL_ERROR "Qt Bluetooth (qtconnectivity) is required for Android builds")
endif()
if(ANDROID AND NOT TARGET Qt6::Positioning)
    message(FATAL_ERROR "Qt Positioning (qtpositioning) is required for Android builds")
endif()

qt_standard_project_setup(REQUIRES 6.8)

qt_add_executable(obdreadr
    src/main.cpp
    src/obd/pids.h src/obd/pids.cpp
    src/obd/elmparser.h src/obd/elmparser.cpp
    src/obd/simecu.h src/obd/simecu.cpp
    src/obd/dtc.h src/obd/dtc.cpp
    src/obd/monitors.h src/obd/monitors.cpp
    src/obd/batching.h src/obd/batching.cpp
    src/obd/vin.h src/obd/vin.cpp
    src/transport/transport.h
    src/transport/tcptransport.h src/transport/tcptransport.cpp
    src/transport/simtransport.h src/transport/simtransport.cpp
    src/elm327.h src/elm327.cpp
    src/sensorseries.h src/sensorseries.cpp
    src/sensormodel.h src/sensormodel.cpp
    src/obdsession.h src/obdsession.cpp
    src/recorder.h src/recorder.cpp
    src/health.h src/health.cpp
    src/alerts.h src/alerts.cpp
    src/battery.h src/battery.cpp
    src/dtchistory.h src/dtchistory.cpp
    src/report.h src/report.cpp
    src/service.h src/service.cpp
    src/drivestyle.h src/drivestyle.cpp
    src/gps.h src/gps.cpp
    src/cars.h src/cars.cpp
    src/derived.h src/derived.cpp
    src/recording.h src/recording.cpp
    src/recordingnames.h src/recordingnames.cpp
    src/customsensors.h src/customsensors.cpp
    src/accel.h src/accel.cpp
    src/language.h src/language.cpp
    src/recordingviewer.h src/recordingviewer.cpp
    src/fuel.h src/fuel.cpp
    src/fuelmeter.h src/fuelmeter.cpp
    src/background.h src/background.cpp
    src/chartbase.h src/chartbase.cpp
    src/linechart.h src/linechart.cpp
    src/overlaychart.h src/overlaychart.cpp
)

# Colours and sizes for every page, as the QML singleton Theme.
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(obdreadr
    URI ObdReadr
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/Theme.qml
        qml/Card.qml
        qml/ConnectPage.qml
        qml/DashboardPage.qml
        qml/SensorCard.qml
        qml/ChartsView.qml
        qml/ValuesView.qml
        qml/OverlayView.qml
        qml/BigValuesView.qml
        qml/SensorPicker.qml
        qml/DiagnosticsPage.qml
        qml/CodesView.qml
        qml/HealthView.qml
        qml/ReadinessView.qml
        qml/TestsView.qml
        qml/BatteryView.qml
        qml/RecordingsPage.qml
        qml/RecordingViewPage.qml
        qml/CustomSensorsPage.qml
        qml/ServicePage.qml
        qml/RowTabs.qml
        qml/SettingsPage.qml
        qml/ConfirmButtons.qml
        qml/AccelPage.qml
        qml/HudPage.qml
        qml/LogPage.qml
        qml/FuelView.qml
        qml/FuelPage.qml
        qml/CarView.qml
)

# Fault code definitions (data/make_dtc_codes.py, MIT), read as :/data/dtc_codes.tsv.
qt_add_resources(obdreadr dtc_codes PREFIX / FILES data/dtc_codes.tsv)

target_include_directories(obdreadr PRIVATE src)

target_link_libraries(obdreadr PRIVATE
    Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2)

# The Georgian translation, as :/i18n/obdreadr_ka.qm; optional, so a Qt
# without its Linguist tools still builds the app (in English).
find_package(Qt6 QUIET COMPONENTS LinguistTools)
if(TARGET Qt6::lrelease)
    qt_add_translations(TARGETS obdreadr
        TS_FILES i18n/obdreadr_ka.ts
        RESOURCE_PREFIX /i18n
        LUPDATE_OPTIONS -no-obsolete -locations none)
else()
    message(WARNING "Qt Linguist tools not found: building without translations")
endif()

if(TARGET Qt6::Bluetooth)
    target_sources(obdreadr PRIVATE
        src/transport/btclassictransport.h src/transport/btclassictransport.cpp
        src/transport/bletransport.h src/transport/bletransport.cpp)
    target_link_libraries(obdreadr PRIVATE Qt6::Bluetooth)
    target_compile_definitions(obdreadr PRIVATE OBD_HAVE_BLUETOOTH)
else()
    message(STATUS "Qt Bluetooth not found: building with Wi-Fi and demo adapters only")
endif()

# The phone's GPS in recordings (speed and position).
if(TARGET Qt6::Positioning)
    target_link_libraries(obdreadr PRIVATE Qt6::Positioning)
    target_compile_definitions(obdreadr PRIVATE OBD_HAVE_POSITIONING)
else()
    message(STATUS "Qt Positioning not found: building without GPS")
endif()

set_target_properties(obdreadr PROPERTIES
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
    QT_ANDROID_PACKAGE_NAME "io.github.skeletonskelettron.obdreadr"
    QT_ANDROID_APP_NAME "OBD Reader"
    QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
    QT_ANDROID_VERSION_CODE "${OBD_VERSION_CODE}"
    # The manifest with the background service, its Java code and icon.
    QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
)

if(NOT ANDROID) # on Android the app is a library packaged by the apk target
    include(GNUInstallDirs)
    install(TARGETS obdreadr
        BUNDLE DESTINATION .
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

# Unit tests for the protocol code (desktop only).
if(NOT ANDROID)
    find_package(Qt6 QUIET COMPONENTS Test)
    if(TARGET Qt6::Test)
        enable_testing()
        qt_add_executable(tst_obd
            tests/tst_obd.cpp
            src/obd/pids.cpp
            src/obd/elmparser.cpp
            src/obd/simecu.cpp
            src/obd/dtc.cpp
            src/obd/monitors.cpp
            src/obd/batching.cpp
            src/obd/vin.cpp
            src/recorder.cpp
            src/sensorseries.cpp
            src/health.cpp
            src/alerts.cpp
            src/battery.cpp
            src/dtchistory.cpp
            src/report.cpp
            src/service.cpp
            src/drivestyle.cpp
            src/gps.cpp
            src/cars.cpp
            src/derived.cpp
            src/recording.cpp
            src/recordingnames.cpp
            src/customsensors.cpp
            src/accel.cpp
            src/fuel.cpp
            src/fuelmeter.h src/fuelmeter.cpp)
        qt_add_resources(tst_obd dtc_codes PREFIX / FILES data/dtc_codes.tsv)
        target_include_directories(tst_obd PRIVATE src)
        target_link_libraries(tst_obd PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Test)
        add_test(NAME tst_obd COMMAND tst_obd)
    endif()
endif()
