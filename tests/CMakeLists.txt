set(AIRPLAY_STARTUP_GUI_REPORT_DIRECTORY "${PROJECT_BINARY_DIR}/test-reports/startup-gui" CACHE PATH "Startup Qt evidence")
file(MAKE_DIRECTORY "${AIRPLAY_STARTUP_GUI_REPORT_DIRECTORY}")

add_library(airplay_test_support INTERFACE)
target_include_directories(airplay_test_support INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(airplay_test_support INTERFACE airplay_app_lib)

add_executable(DiagnosticRestartCoordinatorTest app/DiagnosticRestartCoordinatorTest.cpp)
target_link_libraries(DiagnosticRestartCoordinatorTest PRIVATE airplay_test_support Qt6::Test Qt6::Network)
add_test(NAME DiagnosticRestartCoordinatorTest COMMAND DiagnosticRestartCoordinatorTest)

add_executable(RtssCompatibilityDiagnosticsTest platform/RtssCompatibilityDiagnosticsTest.cpp)
target_link_libraries(RtssCompatibilityDiagnosticsTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME RtssCompatibilityDiagnosticsTest COMMAND RtssCompatibilityDiagnosticsTest)

add_executable(DiagnosticLogFolderActionsTest platform/DiagnosticLogFolderActionsTest.cpp)
target_link_libraries(DiagnosticLogFolderActionsTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME DiagnosticLogFolderActionsTest COMMAND DiagnosticLogFolderActionsTest)

add_executable(DiagnosticLogSinkTest diagnostics/DiagnosticLogSinkTest.cpp)
target_link_libraries(DiagnosticLogSinkTest PRIVATE airplay_test_support Qt6::Test)
add_test(NAME DiagnosticLogSinkTest COMMAND DiagnosticLogSinkTest)

add_executable(DiagnosticActivationTest app/DiagnosticActivationTest.cpp)
target_link_libraries(DiagnosticActivationTest PRIVATE airplay_test_support Qt6::Test)
add_test(NAME DiagnosticActivationTest COMMAND DiagnosticActivationTest -o "${AIRPLAY_STARTUP_GUI_REPORT_DIRECTORY}/DiagnosticActivationTest.txt,txt")

add_executable(DiagnosticLifecycleTest app/DiagnosticLifecycleTest.cpp)
target_link_libraries(DiagnosticLifecycleTest PRIVATE airplay_test_support Qt6::Test)
add_test(NAME DiagnosticLifecycleTest COMMAND DiagnosticLifecycleTest)

add_executable(DiagnosticFailurePresentationTest app/DiagnosticFailurePresentationTest.cpp)
target_link_libraries(DiagnosticFailurePresentationTest PRIVATE airplay_test_support Qt6::Test)
add_test(NAME DiagnosticFailurePresentationTest COMMAND DiagnosticFailurePresentationTest)

add_executable(QtDiagnosticMessageBridgeTest diagnostics/QtDiagnosticMessageBridgeTest.cpp)
target_link_libraries(QtDiagnosticMessageBridgeTest PRIVATE airplay_test_support Qt6::Test)
add_test(NAME QtDiagnosticMessageBridgeTest COMMAND QtDiagnosticMessageBridgeTest)

add_executable(DiagnosticSanitizerTest diagnostics/DiagnosticSanitizerTest.cpp)
target_link_libraries(DiagnosticSanitizerTest PRIVATE airplay_test_support Qt6::Test)
add_test(NAME DiagnosticSanitizerTest COMMAND DiagnosticSanitizerTest)

add_executable(DiagnosticSessionTest diagnostics/DiagnosticSessionTest.cpp)
target_link_libraries(DiagnosticSessionTest PRIVATE airplay_test_support Qt6::Test)
add_test(NAME DiagnosticSessionTest COMMAND DiagnosticSessionTest
    -o "${AIRPLAY_STARTUP_GUI_REPORT_DIRECTORY}/DiagnosticSessionTest.txt,txt")

add_executable(ThirdPartyDiagnosticTranslatorTest diagnostics/ThirdPartyDiagnosticTranslatorTest.cpp)
target_link_libraries(ThirdPartyDiagnosticTranslatorTest PRIVATE airplay_test_support Qt6::Test)
add_test(NAME ThirdPartyDiagnosticTranslatorTest COMMAND ThirdPartyDiagnosticTranslatorTest)

add_executable(UiMessageTest app/UiMessageTest.cpp)
target_link_libraries(UiMessageTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME UiMessageTest COMMAND UiMessageTest)

add_executable(SettingsApplyTypesTest app/SettingsApplyTypesTest.cpp)
target_link_libraries(SettingsApplyTypesTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME SettingsApplyTypesTest COMMAND SettingsApplyTypesTest)

add_executable(DeferredSettingsLifecycleTest app/DeferredSettingsLifecycleTest.cpp)
target_link_libraries(DeferredSettingsLifecycleTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME DeferredSettingsLifecycleTest COMMAND DeferredSettingsLifecycleTest)

add_executable(SettingsApplyCoordinatorTest app/SettingsApplyCoordinatorTest.cpp)
target_link_libraries(SettingsApplyCoordinatorTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME SettingsApplyCoordinatorTest COMMAND SettingsApplyCoordinatorTest)

add_executable(MainWindowSmokeTest app/MainWindowSmokeTest.cpp)
target_link_libraries(MainWindowSmokeTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME MainWindowSmokeTest COMMAND MainWindowSmokeTest)

add_executable(UiDiagnosticLoggingTest app/UiDiagnosticLoggingTest.cpp)
target_link_libraries(UiDiagnosticLoggingTest PRIVATE airplay_test_support Qt6::Test)
add_test(NAME UiDiagnosticLoggingTest COMMAND UiDiagnosticLoggingTest)

add_executable(RecordingStartupCleanupTest app/RecordingStartupCleanupTest.cpp)
target_link_libraries(RecordingStartupCleanupTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME RecordingStartupCleanupTest COMMAND RecordingStartupCleanupTest)

set(AIRPLAY_ENABLE_WINDOWS_QPA_TESTS_DEFAULT ON)
if(DEFINED ENV{CI})
    set(AIRPLAY_ENABLE_WINDOWS_QPA_TESTS_DEFAULT OFF)
endif()
option(AIRPLAY_ENABLE_WINDOWS_QPA_TESTS "Enable tests that require the Windows QPA platform" ${AIRPLAY_ENABLE_WINDOWS_QPA_TESTS_DEFAULT})

if(WIN32 AND AIRPLAY_ENABLE_WINDOWS_QPA_TESTS)
    add_test(NAME MainWindowTopmostFlickerTest COMMAND MainWindowSmokeTest visibleAlwaysOnTopToggleDoesNotHideOrShowWindow)
    add_test(NAME MainWindowNativeAspectSizingTest COMMAND MainWindowSmokeTest nativeAspectSizingAdjustsPendingRightEdgeRect)
    add_test(NAME MainWindowNativeLeftAspectSizingTest COMMAND MainWindowSmokeTest nativeAspectSizingAdjustsPendingLeftEdgeRect)
    add_test(NAME MainWindowSmokeTestNativeOverlayStacking COMMAND MainWindowSmokeTest videoSurfaceDoesNotCoverVisibleOverlays)
    add_test(NAME MainWindowNativeFullscreenKeysTest COMMAND MainWindowSmokeTest nativeFullscreenKeysRespectFocusAndModalControls)
    add_test(NAME MainWindowNativeFullscreenAspectTest COMMAND MainWindowSmokeTest nativeFullscreenSuspendsAspectSizingAndVideoResize)
    add_test(NAME MainWindowNativeFullscreenTopmostTest COMMAND MainWindowSmokeTest nativeFullscreenPreservesTopmostWindowStyle)
endif()

add_executable(AppSettingsTest app/AppSettingsTest.cpp)
target_link_libraries(AppSettingsTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME AppSettingsTest COMMAND AppSettingsTest)

add_executable(AppSettingsStoreTest app/AppSettingsStoreTest.cpp)
target_link_libraries(AppSettingsStoreTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME AppSettingsStoreTest COMMAND AppSettingsStoreTest)

add_executable(LanguageManagerTest app/LanguageManagerTest.cpp)
target_link_libraries(LanguageManagerTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME LanguageManagerTest COMMAND LanguageManagerTest -o "${AIRPLAY_STARTUP_GUI_REPORT_DIRECTORY}/LanguageManagerTest.txt,txt")

add_executable(WindowStateStoreTest app/WindowStateStoreTest.cpp)
target_link_libraries(WindowStateStoreTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME WindowStateStoreTest COMMAND WindowStateStoreTest)

add_executable(ShortcutActionKeyTest app/ShortcutActionKeyTest.cpp)
target_link_libraries(ShortcutActionKeyTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME ShortcutActionKeyTest COMMAND ShortcutActionKeyTest)

add_executable(ToolbarWidgetTest app/ToolbarWidgetTest.cpp)
target_link_libraries(ToolbarWidgetTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME ToolbarWidgetTest COMMAND ToolbarWidgetTest)

add_executable(SettingsDialogTest app/SettingsDialogTest.cpp)
target_link_libraries(SettingsDialogTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME SettingsDialogTest COMMAND SettingsDialogTest)
add_test(NAME SettingsDialogHighDpiTest COMMAND SettingsDialogTest initialWindowFitsAvailableScreen)

add_executable(HotkeyServiceTest platform/HotkeyServiceTest.cpp)
target_link_libraries(HotkeyServiceTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME HotkeyServiceTest COMMAND HotkeyServiceTest)

add_executable(RecordingPathActionsTest platform/RecordingPathActionsTest.cpp)
target_link_libraries(RecordingPathActionsTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME RecordingPathActionsTest COMMAND RecordingPathActionsTest)

add_executable(AspectRatioSizingTest platform/AspectRatioSizingTest.cpp)
target_link_libraries(AspectRatioSizingTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME AspectRatioSizingTest COMMAND AspectRatioSizingTest)

add_executable(WindowsWindowBehaviorTest platform/WindowsWindowBehaviorTest.cpp)
target_link_libraries(WindowsWindowBehaviorTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME WindowsWindowBehaviorTest COMMAND WindowsWindowBehaviorTest)

add_executable(DependencyDiagnosticsTest platform/DependencyDiagnosticsTest.cpp)
target_link_libraries(DependencyDiagnosticsTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME DependencyDiagnosticsTest COMMAND DependencyDiagnosticsTest)

add_executable(EnvironmentDiagnosticsTest platform/EnvironmentDiagnosticsTest.cpp)
target_link_libraries(EnvironmentDiagnosticsTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME EnvironmentDiagnosticsTest COMMAND EnvironmentDiagnosticsTest)

add_executable(NetworkDiagnosticsMonitorTest platform/NetworkDiagnosticsMonitorTest.cpp)
target_link_libraries(NetworkDiagnosticsMonitorTest PRIVATE airplay_test_support Qt6::Test)
add_test(NAME NetworkDiagnosticsMonitorTest COMMAND NetworkDiagnosticsMonitorTest)

add_executable(MdnsPublisherTest platform/MdnsPublisherTest.cpp)
target_link_libraries(MdnsPublisherTest PRIVATE airplay_app_lib Qt6::Test)
target_include_directories(MdnsPublisherTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME MdnsPublisherTest COMMAND MdnsPublisherTest)

if(AIRPLAY_WITH_UXPLAY)
    add_subdirectory(mdns)

    add_executable(DnsParserSecurityTest mdns/DnsParserSecurityTest.cpp)
    target_link_libraries(DnsParserSecurityTest PRIVATE qmdnsengine Qt6::Test)
    add_dependencies(DnsParserSecurityTest qmdns_runtime)
    add_test(NAME DnsParserSecurityTest COMMAND DnsParserSecurityTest)

    add_executable(MdnsServerAdapterTest platform/MdnsServerAdapterTest.cpp)
    target_link_libraries(MdnsServerAdapterTest PRIVATE airplay_app_lib Qt6::Test)
    target_include_directories(MdnsServerAdapterTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    get_target_property(_qmdns_test_inc qmdnsengine INTERFACE_INCLUDE_DIRECTORIES)
    if(_qmdns_test_inc)
        target_include_directories(MdnsServerAdapterTest PRIVATE ${_qmdns_test_inc})
    endif()
    target_link_libraries(MdnsServerAdapterTest PRIVATE qmdnsengine)
    add_test(NAME MdnsServerAdapterTest COMMAND MdnsServerAdapterTest)
endif()

add_executable(DiscoveryRestartControllerTest backend/DiscoveryRestartControllerTest.cpp)
target_link_libraries(DiscoveryRestartControllerTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME DiscoveryRestartControllerTest COMMAND DiscoveryRestartControllerTest)

add_executable(ReceiverStatePolicyTest backend/ReceiverStatePolicyTest.cpp)
target_link_libraries(ReceiverStatePolicyTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME ReceiverStatePolicyTest COMMAND ReceiverStatePolicyTest)

add_executable(ReceiverConfigurationChangeTest backend/ReceiverConfigurationChangeTest.cpp)
target_link_libraries(ReceiverConfigurationChangeTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME ReceiverConfigurationChangeTest COMMAND ReceiverConfigurationChangeTest)

add_executable(AirPlayReceiverTest backend/AirPlayReceiverTest.cpp)
target_link_libraries(AirPlayReceiverTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME AirPlayReceiverTest COMMAND AirPlayReceiverTest)

add_executable(RecordingFileTransactionTest backend/RecordingFileTransactionTest.cpp)
target_link_libraries(RecordingFileTransactionTest PRIVATE airplay_app_lib Qt6::Test)
if(WIN32)
    target_link_libraries(RecordingFileTransactionTest PRIVATE advapi32)
endif()
add_test(NAME RecordingFileTransactionTest COMMAND RecordingFileTransactionTest
    -o "${AIRPLAY_STARTUP_GUI_REPORT_DIRECTORY}/RecordingFileTransactionTest.txt,txt")

add_executable(RecordingTimelineTest backend/RecordingTimelineTest.cpp)
target_link_libraries(RecordingTimelineTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME RecordingTimelineTest COMMAND RecordingTimelineTest)

add_executable(UxPlayReceiverConfigTest backend/UxPlayReceiverConfigTest.cpp)
target_link_libraries(UxPlayReceiverConfigTest PRIVATE airplay_app_lib Qt6::Test)
if(AIRPLAY_WITH_UXPLAY)
    target_include_directories(UxPlayReceiverConfigTest PRIVATE "${PROJECT_SOURCE_DIR}/third_party/uxplay")
    target_link_libraries(UxPlayReceiverConfigTest PRIVATE renderers)
endif()
add_test(NAME UxPlayReceiverConfigTest COMMAND UxPlayReceiverConfigTest)

if(AIRPLAY_WITH_UXPLAY)
    add_executable(UxPlayDiscoveryTest backend/UxPlayDiscoveryTest.cpp)
    target_link_libraries(UxPlayDiscoveryTest PRIVATE airplay_app_lib Qt6::Test)
    target_include_directories(UxPlayDiscoveryTest PRIVATE "${PROJECT_SOURCE_DIR}/third_party/uxplay")
    target_link_libraries(UxPlayDiscoveryTest PRIVATE renderers)
    add_test(NAME UxPlayDiscoveryTest COMMAND UxPlayDiscoveryTest)
endif()

if(AIRPLAY_WITH_UXPLAY)
    add_executable(VideoRendererLifecycleTest backend/VideoRendererLifecycleTest.cpp)
    target_link_libraries(VideoRendererLifecycleTest PRIVATE airplay_app_lib Qt6::Test)
    target_include_directories(VideoRendererLifecycleTest PRIVATE "${PROJECT_SOURCE_DIR}/third_party/uxplay")
    target_link_libraries(VideoRendererLifecycleTest PRIVATE renderers)
    add_test(NAME VideoRendererLifecycleTest COMMAND VideoRendererLifecycleTest)
endif()

add_executable(VideoFrameBridgeTest backend/VideoFrameBridgeTest.cpp)
target_link_libraries(VideoFrameBridgeTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME VideoFrameBridgeTest COMMAND VideoFrameBridgeTest)

if(AIRPLAY_WITH_UXPLAY)
    add_executable(GstAppSinkFrameSourceTest backend/GstAppSinkFrameSourceTest.cpp)
    target_link_libraries(GstAppSinkFrameSourceTest PRIVATE airplay_app_lib Qt6::Test renderers)
    add_test(NAME GstAppSinkFrameSourceTest COMMAND GstAppSinkFrameSourceTest)

    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GST_PBUTILS REQUIRED IMPORTED_TARGET gstreamer-pbutils-1.0)
    add_executable(GstSampleQueueTest backend/GstSampleQueueTest.cpp)
    target_link_libraries(GstSampleQueueTest PRIVATE
        airplay_app_lib
        Qt6::Test
        renderers
    )
    add_test(NAME GstSampleQueueTest COMMAND GstSampleQueueTest)

    add_executable(RecordingMuxFeasibilityTest backend/RecordingMuxFeasibilityTest.cpp)
    target_link_libraries(RecordingMuxFeasibilityTest PRIVATE
        airplay_app_lib
        Qt6::Test
        renderers
        PkgConfig::GST_PBUTILS
    )
    add_test(NAME RecordingMuxFeasibilityTest COMMAND RecordingMuxFeasibilityTest)

    add_executable(GstRecordingPipelineTest backend/GstRecordingPipelineTest.cpp)
    target_link_libraries(GstRecordingPipelineTest PRIVATE
        airplay_app_lib
        Qt6::Test
        renderers
        PkgConfig::GST_PBUTILS
    )
    add_test(NAME GstRecordingPipelineTest COMMAND GstRecordingPipelineTest
        -o "${AIRPLAY_STARTUP_GUI_REPORT_DIRECTORY}/GstRecordingPipelineTest.txt,txt")

    add_executable(RecordingControllerTest backend/RecordingControllerTest.cpp)
    target_link_libraries(RecordingControllerTest PRIVATE
        airplay_app_lib
        Qt6::Test
        renderers
        PkgConfig::GST_PBUTILS
    )
    # Keep CMake as the launcher: this has been the stable Windows boundary
    # across loader and antivirus timing variations while preserving CTest env.
    add_test(NAME RecordingControllerTest
        COMMAND ${CMAKE_COMMAND} -E env $<TARGET_FILE:RecordingControllerTest>
            -o "${AIRPLAY_STARTUP_GUI_REPORT_DIRECTORY}/RecordingControllerTest.txt,txt")

    add_executable(RecordingSyntheticMp4Test backend/RecordingSyntheticMp4Test.cpp)
    target_link_libraries(RecordingSyntheticMp4Test PRIVATE
        airplay_app_lib
        Qt6::Test
        renderers
        PkgConfig::GST_PBUTILS
    )
    # QtTest's console text output is not captured by CTest on Windows.  One
    # CTest invocation runs this named test once, so this target-local file has
    # no concurrent writer and preserves failure diagnostics.
    add_test(NAME RecordingSyntheticMp4Test
        COMMAND ${CMAKE_COMMAND} -E env $<TARGET_FILE:RecordingSyntheticMp4Test>
            -o ${CMAKE_CURRENT_BINARY_DIR}/RecordingSyntheticMp4Test-results.txt,txt)
    get_filename_component(AIRPLAY_GSTREAMER_BIN_DIR "${PKG_CONFIG_EXECUTABLE}" DIRECTORY)
endif()

add_executable(VideoSurfaceWidgetTest app/VideoSurfaceWidgetTest.cpp)
target_link_libraries(VideoSurfaceWidgetTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME VideoSurfaceWidgetTest COMMAND VideoSurfaceWidgetTest)

add_executable(VideoRenderGeometryTest app/VideoRenderGeometryTest.cpp)
target_link_libraries(VideoRenderGeometryTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME VideoRenderGeometryTest COMMAND VideoRenderGeometryTest)

set(AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY
    "${PROJECT_BINARY_DIR}/tr"
    CACHE PATH "Short ASCII runtime parent for native GStreamer tests")
file(MAKE_DIRECTORY "${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}")
find_program(AIRPLAY_POWERSHELL NAMES powershell pwsh)
if(AIRPLAY_POWERSHELL)
    add_test(
        NAME PortablePackageValidationTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/PortablePackageValidationTest.ps1"
            -ProjectRoot "${PROJECT_SOURCE_DIR}"
    )
    add_test(
        NAME RunScriptTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/RunScriptTest.ps1"
            -ProjectRoot "${PROJECT_SOURCE_DIR}"
            -RuntimeDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}"
    )
endif()


get_target_property(AIRPLAY_QT_CORE_LOCATION Qt6::Core IMPORTED_LOCATION_RELEASE)
if(NOT AIRPLAY_QT_CORE_LOCATION)
    get_target_property(AIRPLAY_QT_CORE_LOCATION Qt6::Core IMPORTED_LOCATION)
endif()
get_filename_component(AIRPLAY_QT_BIN_DIR "${AIRPLAY_QT_CORE_LOCATION}" DIRECTORY)
get_target_property(AIRPLAY_QMAKE_LOCATION Qt6::qmake IMPORTED_LOCATION)
if(NOT AIRPLAY_QMAKE_LOCATION)
    get_target_property(AIRPLAY_QMAKE_LOCATION Qt6::qmake IMPORTED_LOCATION_RELEASE)
endif()
execute_process(
    COMMAND "${AIRPLAY_QMAKE_LOCATION}" -query QT_INSTALL_PLUGINS
    OUTPUT_VARIABLE AIRPLAY_QT_PLUGIN_DIR
    OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE AIRPLAY_QT_PLUGIN_QUERY_RESULT
)
if(NOT AIRPLAY_QT_PLUGIN_QUERY_RESULT EQUAL 0 OR NOT AIRPLAY_QT_PLUGIN_DIR)
    message(FATAL_ERROR "Could not query the Qt plugin directory")
endif()

if(AIRPLAY_POWERSHELL AND AIRPLAY_CPU_BASELINE STREQUAL "x86-64"
   AND CMAKE_GENERATOR STREQUAL "Ninja")
    add_test(NAME CpuCompatibilityTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/CpuCompatibilityTest.ps1"
            -BuildDirectory "${PROJECT_BINARY_DIR}")
    set_tests_properties(CpuCompatibilityTest PROPERTIES TIMEOUT 30)
endif()
if(AIRPLAY_POWERSHELL AND NOT AIRPLAY_WITH_UXPLAY)
    add_test(
        NAME OffBuildDependencyTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/OffBuildDependencyTest.ps1"
            -Executable $<TARGET_FILE:airplay_receiver>
            -SmokeTestExecutable $<TARGET_FILE:VideoFrameBridgeTest>
            -Objdump "${AIRPLAY_QT_BIN_DIR}/objdump.exe"
            -DependencyBinDirectory "${AIRPLAY_QT_BIN_DIR}"
            -QtPluginDirectory "${AIRPLAY_QT_PLUGIN_DIR}"
            -ReportDirectory "${PROJECT_BINARY_DIR}/off-dependency-report"
    )
    set_tests_properties(OffBuildDependencyTest PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
        TIMEOUT 120
    )
endif()

if(AIRPLAY_WITH_UXPLAY)
    add_executable(GlibApplicationIdentityProcessTest backend/GlibApplicationIdentityProcessTest.cpp)
    target_link_libraries(GlibApplicationIdentityProcessTest PRIVATE airplay_app_lib)
    foreach(_mode same rename reset preseed program)
        add_test(NAME GlibApplicationIdentity_${_mode}Test
            COMMAND GlibApplicationIdentityProcessTest ${_mode})
        set_tests_properties(GlibApplicationIdentity_${_mode}Test PROPERTIES
            ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR};PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}"
            TIMEOUT 30 RUN_SERIAL TRUE)
    endforeach()
endif()
if(AIRPLAY_POWERSHELL AND AIRPLAY_WITH_UXPLAY)
    add_test(
        NAME RuntimePathCompatibilityProcessTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/RuntimePathCompatibilityProcessTest.ps1"
            -Executable $<TARGET_FILE:airplay_receiver>
    )
    set_tests_properties(RuntimePathCompatibilityProcessTest PROPERTIES
        ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR};PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}"
        SKIP_RETURN_CODE 77
        TIMEOUT 30
    )
    add_executable(GStreamerStartupProbe app/GStreamerStartupProbe.cpp)
    target_link_libraries(GStreamerStartupProbe PRIVATE airplay_test_support PkgConfig::GST_PBUTILS)
    add_library(GStreamerNonPluginFixture SHARED support/GStreamerNonPluginFixture.cpp)
    set_target_properties(GStreamerNonPluginFixture PROPERTIES PREFIX "" AUTOMOC OFF)
    set(AIRPLAY_STARTUP_ACCEPTANCE_REPORT_DIRECTORY
        "${PROJECT_BINARY_DIR}/test-reports/gstreamer-startup-acceptance"
        CACHE PATH "Report directory for real GStreamer startup acceptance")
    add_test(NAME GStreamerStartupProcessContainmentTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/StartupProcessContainmentTest.ps1"
            -Mode Regression
            -ReportDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_REPORT_DIRECTORY}/process-containment")
    set_tests_properties(GStreamerStartupProcessContainmentTest PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
    get_filename_component(_gst_prefix "${AIRPLAY_GSTREAMER_BIN_DIR}" DIRECTORY)
    set(AIRPLAY_CACHE_WORKER_REPORT_DIRECTORY
        "${PROJECT_BINARY_DIR}/test-reports/cache-worker"
        CACHE PATH "Cache worker test evidence")
    add_test(NAME GStreamerStartupCacheWorkerProcessTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/GStreamerStartupCacheWorkerProcessTest.ps1"
            -Executable $<TARGET_FILE:airplay_receiver>
            -ProbeExecutable $<TARGET_FILE:GStreamerStartupProbe>
            -ProcessFixtureExecutable $<TARGET_FILE:GStreamerCacheProcessFixture>
            -CoordinatorExecutable $<TARGET_FILE:GStreamerStartupCacheTest>
            -NonPluginDll $<TARGET_FILE:GStreamerNonPluginFixture>
            -Objdump "${AIRPLAY_GSTREAMER_BIN_DIR}/objdump.exe"
            -DependencyBinDirectory "${AIRPLAY_GSTREAMER_BIN_DIR}"
            -QtPluginDirectory "${AIRPLAY_QT_PLUGIN_DIR}"
            -GStreamerPluginDirectory "${_gst_prefix}/lib/gstreamer-1.0"
            -ScannerExecutable "${_gst_prefix}/libexec/gstreamer-1.0/gst-plugin-scanner.exe"
            -ReportDirectory "${AIRPLAY_CACHE_WORKER_REPORT_DIRECTORY}"
            -RuntimeDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}")
    add_dependencies(airplay_receiver GStreamerCacheProcessFixture)
    set_tests_properties(GStreamerStartupCacheWorkerProcessTest PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}"
        TIMEOUT 180 RUN_SERIAL TRUE)
    add_test(NAME GStreamerPackagePluginsProcessTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/GStreamerPackagePluginsProcessTest.ps1"
            -ProjectRoot "${PROJECT_SOURCE_DIR}"
            -Inspector "${AIRPLAY_GSTREAMER_BIN_DIR}/gst-inspect-1.0.exe"
            -NonPluginDll $<TARGET_FILE:GStreamerNonPluginFixture>
            -Objdump "${AIRPLAY_GSTREAMER_BIN_DIR}/objdump.exe"
            -DependencyBinDirectory "${AIRPLAY_GSTREAMER_BIN_DIR}"
            -GStreamerPluginDirectory "${_gst_prefix}/lib/gstreamer-1.0"
            -ReportDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_REPORT_DIRECTORY}/package-plugins"
            -RuntimeDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}")
    set_tests_properties(GStreamerPackagePluginsProcessTest PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}"
        TIMEOUT 240 RUN_SERIAL TRUE)
    add_test(NAME GStreamerRegistryDeploymentProcessTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/GStreamerRegistryDeploymentProcessTest.ps1"
            -ProjectRoot "${PROJECT_SOURCE_DIR}"
            -StorageExecutable $<TARGET_FILE:GStreamerCacheStorageTest>
            -Inspector "${AIRPLAY_GSTREAMER_BIN_DIR}/gst-inspect-1.0.exe"
            -ScannerExecutable "${_gst_prefix}/libexec/gstreamer-1.0/gst-plugin-scanner.exe"
            -Objdump "${AIRPLAY_GSTREAMER_BIN_DIR}/objdump.exe"
            -DependencyBinDirectory "${AIRPLAY_GSTREAMER_BIN_DIR}"
            -GStreamerPluginDirectory "${_gst_prefix}/lib/gstreamer-1.0"
            -ReportDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_REPORT_DIRECTORY}/registry-deployment"
            -RuntimeDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}")
    set_tests_properties(GStreamerRegistryDeploymentProcessTest PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}"
        TIMEOUT 240 RUN_SERIAL TRUE)

    add_test(NAME GStreamerStartupCacheProcessTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/GStreamerStartupCacheProcessTest.ps1"
            -Executable $<TARGET_FILE:airplay_receiver>
            -ProbeExecutable $<TARGET_FILE:GStreamerStartupProbe>
            -NonPluginDll $<TARGET_FILE:GStreamerNonPluginFixture>
            -Objdump "${AIRPLAY_GSTREAMER_BIN_DIR}/objdump.exe"
            -DependencyBinDirectory "${AIRPLAY_GSTREAMER_BIN_DIR}"
            -QtPluginDirectory "${AIRPLAY_QT_PLUGIN_DIR}"
            -GStreamerPluginDirectory "${_gst_prefix}/lib/gstreamer-1.0"
            -ScannerExecutable "${_gst_prefix}/libexec/gstreamer-1.0/gst-plugin-scanner.exe"
            -ReportDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_REPORT_DIRECTORY}/cache"
            -RuntimeDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}")
    set_tests_properties(GStreamerStartupCacheProcessTest PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}" TIMEOUT 240 RUN_SERIAL TRUE)
    add_test(NAME GStreamerStartupCacheCancelProcessTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/GStreamerStartupCacheProcessTest.ps1"
            -Executable $<TARGET_FILE:airplay_receiver>
            -ProbeExecutable $<TARGET_FILE:GStreamerStartupProbe>
            -NonPluginDll $<TARGET_FILE:GStreamerNonPluginFixture>
            -Objdump "${AIRPLAY_GSTREAMER_BIN_DIR}/objdump.exe"
            -DependencyBinDirectory "${AIRPLAY_GSTREAMER_BIN_DIR}"
            -QtPluginDirectory "${AIRPLAY_QT_PLUGIN_DIR}"
            -GStreamerPluginDirectory "${_gst_prefix}/lib/gstreamer-1.0"
            -ScannerExecutable "${_gst_prefix}/libexec/gstreamer-1.0/gst-plugin-scanner.exe"
            -ReportDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_REPORT_DIRECTORY}/cache-cancel"
            -RuntimeDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}" -CacheCase cancel)
    set_tests_properties(GStreamerStartupCacheCancelProcessTest PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}" TIMEOUT 120 RUN_SERIAL TRUE)
    add_test(NAME GStreamerStartupCacheReadDeniedReadyProcessTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/GStreamerStartupCacheProcessTest.ps1"
            -Executable $<TARGET_FILE:airplay_receiver>
            -ProbeExecutable $<TARGET_FILE:GStreamerStartupProbe>
            -NonPluginDll $<TARGET_FILE:GStreamerNonPluginFixture>
            -Objdump "${AIRPLAY_GSTREAMER_BIN_DIR}/objdump.exe"
            -DependencyBinDirectory "${AIRPLAY_GSTREAMER_BIN_DIR}"
            -QtPluginDirectory "${AIRPLAY_QT_PLUGIN_DIR}"
            -GStreamerPluginDirectory "${_gst_prefix}/lib/gstreamer-1.0"
            -ScannerExecutable "${_gst_prefix}/libexec/gstreamer-1.0/gst-plugin-scanner.exe"
            -ReportDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_REPORT_DIRECTORY}/cache-unreadable-ready"
            -RuntimeDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}" -CacheCase unreadable-ready)
    set_tests_properties(GStreamerStartupCacheReadDeniedReadyProcessTest PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}" TIMEOUT 120 RUN_SERIAL TRUE)
    add_test(NAME GStreamerStartupCacheReadDeniedNotReadyProcessTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/GStreamerStartupCacheProcessTest.ps1"
            -Executable $<TARGET_FILE:airplay_receiver>
            -ProbeExecutable $<TARGET_FILE:GStreamerStartupProbe>
            -NonPluginDll $<TARGET_FILE:GStreamerNonPluginFixture>
            -Objdump "${AIRPLAY_GSTREAMER_BIN_DIR}/objdump.exe"
            -DependencyBinDirectory "${AIRPLAY_GSTREAMER_BIN_DIR}"
            -QtPluginDirectory "${AIRPLAY_QT_PLUGIN_DIR}"
            -GStreamerPluginDirectory "${_gst_prefix}/lib/gstreamer-1.0"
            -ScannerExecutable "${_gst_prefix}/libexec/gstreamer-1.0/gst-plugin-scanner.exe"
            -ReportDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_REPORT_DIRECTORY}/cache-unreadable-missing-app"
            -RuntimeDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}" -CacheCase unreadable-missing-app)
    set_tests_properties(GStreamerStartupCacheReadDeniedNotReadyProcessTest PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}" TIMEOUT 120 RUN_SERIAL TRUE)
    add_test(NAME GStreamerStartupCacheInputReadDeniedReadyProcessTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/GStreamerStartupCacheProcessTest.ps1"
            -Executable $<TARGET_FILE:airplay_receiver>
            -ProbeExecutable $<TARGET_FILE:GStreamerStartupProbe>
            -NonPluginDll $<TARGET_FILE:GStreamerNonPluginFixture>
            -Objdump "${AIRPLAY_GSTREAMER_BIN_DIR}/objdump.exe"
            -DependencyBinDirectory "${AIRPLAY_GSTREAMER_BIN_DIR}"
            -QtPluginDirectory "${AIRPLAY_QT_PLUGIN_DIR}"
            -GStreamerPluginDirectory "${_gst_prefix}/lib/gstreamer-1.0"
            -ScannerExecutable "${_gst_prefix}/libexec/gstreamer-1.0/gst-plugin-scanner.exe"
            -ReportDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_REPORT_DIRECTORY}/cache-input-denied-ready"
            -RuntimeDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}" -CacheCase input-denied-ready)
    set_tests_properties(GStreamerStartupCacheInputReadDeniedReadyProcessTest PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}" TIMEOUT 120 RUN_SERIAL TRUE)
    add_test(NAME GStreamerStartupCacheInputReadDeniedNotReadyProcessTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/GStreamerStartupCacheProcessTest.ps1"
            -Executable $<TARGET_FILE:airplay_receiver>
            -ProbeExecutable $<TARGET_FILE:GStreamerStartupProbe>
            -NonPluginDll $<TARGET_FILE:GStreamerNonPluginFixture>
            -Objdump "${AIRPLAY_GSTREAMER_BIN_DIR}/objdump.exe"
            -DependencyBinDirectory "${AIRPLAY_GSTREAMER_BIN_DIR}"
            -QtPluginDirectory "${AIRPLAY_QT_PLUGIN_DIR}"
            -GStreamerPluginDirectory "${_gst_prefix}/lib/gstreamer-1.0"
            -ScannerExecutable "${_gst_prefix}/libexec/gstreamer-1.0/gst-plugin-scanner.exe"
            -ReportDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_REPORT_DIRECTORY}/cache-input-denied-missing-app"
            -RuntimeDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}" -CacheCase input-denied-missing-app)
    set_tests_properties(GStreamerStartupCacheInputReadDeniedNotReadyProcessTest PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}" TIMEOUT 120 RUN_SERIAL TRUE)
    add_test(NAME GStreamerStartupCacheHealthyReuseProcessTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/GStreamerStartupCacheProcessTest.ps1"
            -Executable $<TARGET_FILE:airplay_receiver>
            -ProbeExecutable $<TARGET_FILE:GStreamerStartupProbe>
            -NonPluginDll $<TARGET_FILE:GStreamerNonPluginFixture>
            -Objdump "${AIRPLAY_GSTREAMER_BIN_DIR}/objdump.exe"
            -DependencyBinDirectory "${AIRPLAY_GSTREAMER_BIN_DIR}"
            -QtPluginDirectory "${AIRPLAY_QT_PLUGIN_DIR}"
            -GStreamerPluginDirectory "${_gst_prefix}/lib/gstreamer-1.0"
            -ScannerExecutable "${_gst_prefix}/libexec/gstreamer-1.0/gst-plugin-scanner.exe"
            -ReportDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_REPORT_DIRECTORY}/cache-healthy-reuse"
            -RuntimeDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}" -CacheCase healthy-held)
    set_tests_properties(GStreamerStartupCacheHealthyReuseProcessTest PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}" TIMEOUT 120 RUN_SERIAL TRUE)
    foreach(_mode Acceptance DetectionBypass DuplicateDialog HealthyAsNegative WrongReason)
        if(_mode STREQUAL "Acceptance")
            set(_test_name GStreamerPluginReadinessProcessTest)
            set(_control_argument)
        else()
            set(_test_name GStreamerStartup${_mode}ControlTest)
            set(_control_argument -ExpectRejection)
        endif()
        add_test(NAME ${_test_name}
            COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
                -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/GStreamerPluginReadinessProcessTest.ps1"
                -Executable $<TARGET_FILE:airplay_receiver>
                -ProbeExecutable $<TARGET_FILE:GStreamerStartupProbe>
                -NonPluginDll $<TARGET_FILE:GStreamerNonPluginFixture>
                -Objdump "${AIRPLAY_GSTREAMER_BIN_DIR}/objdump.exe"
                -DependencyBinDirectory "${AIRPLAY_GSTREAMER_BIN_DIR}"
                -QtPluginDirectory "${AIRPLAY_QT_PLUGIN_DIR}"
                -GStreamerPluginDirectory "${_gst_prefix}/lib/gstreamer-1.0"
                -ScannerExecutable "${_gst_prefix}/libexec/gstreamer-1.0/gst-plugin-scanner.exe"
                -ReportDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_REPORT_DIRECTORY}/${_mode}"
                -RuntimeDirectory "${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}"
                -Mode ${_mode} ${_control_argument})
        set_tests_properties(${_test_name} PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}"
            TIMEOUT 240 RUN_SERIAL TRUE)
    endforeach()
endif()

set(AIRPLAY_QT_TESTS
    RtssCompatibilityDiagnosticsTest
    DiagnosticRestartCoordinatorTest
    DiagnosticLogFolderActionsTest
    DiagnosticLogSinkTest
    DiagnosticActivationTest
    DiagnosticLifecycleTest
    DiagnosticFailurePresentationTest
    QtDiagnosticMessageBridgeTest
    DiagnosticSanitizerTest
    DiagnosticSessionTest
    ThirdPartyDiagnosticTranslatorTest
    SettingsApplyTypesTest
    SettingsApplyCoordinatorTest
    DeferredSettingsLifecycleTest
    UiMessageTest
    MainWindowSmokeTest
    UiDiagnosticLoggingTest
    RecordingStartupCleanupTest
    AppSettingsTest
    AppSettingsStoreTest
    LanguageManagerTest
    WindowStateStoreTest
    ShortcutActionKeyTest
    ToolbarWidgetTest
    SettingsDialogTest
    SettingsDialogHighDpiTest
    HotkeyServiceTest
    RecordingPathActionsTest
    AspectRatioSizingTest
    WindowsWindowBehaviorTest
    DependencyDiagnosticsTest
    EnvironmentDiagnosticsTest
    NetworkDiagnosticsMonitorTest
    MdnsPublisherTest
    DiscoveryRestartControllerTest
    ReceiverStatePolicyTest
    ReceiverConfigurationChangeTest
    AirPlayReceiverTest
    RecordingFileTransactionTest
    RecordingTimelineTest
    UxPlayReceiverConfigTest
    VideoSurfaceWidgetTest
    VideoFrameBridgeTest
    VideoRenderGeometryTest
)
if(AIRPLAY_WITH_UXPLAY)
    list(APPEND AIRPLAY_QT_TESTS UxPlayDiscoveryTest MdnsServerAdapterTest VideoRendererLifecycleTest GstAppSinkFrameSourceTest GstSampleQueueTest RecordingMuxFeasibilityTest GstRecordingPipelineTest RecordingControllerTest RecordingSyntheticMp4Test)
    list(APPEND AIRPLAY_QT_TESTS DnsParserSecurityTest)
endif()
foreach(AIRPLAY_QT_TEST IN LISTS AIRPLAY_QT_TESTS)
    set_tests_properties(${AIRPLAY_QT_TEST} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${AIRPLAY_QT_PLUGIN_DIR}"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
    )
endforeach()

set_tests_properties(SettingsDialogHighDpiTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${AIRPLAY_QT_PLUGIN_DIR};QT_SCALE_FACTOR=2"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
)

if(AIRPLAY_WITH_UXPLAY)
    set_tests_properties(GstAppSinkFrameSourceTest GstSampleQueueTest RecordingMuxFeasibilityTest GstRecordingPipelineTest RecordingControllerTest RecordingSyntheticMp4Test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${AIRPLAY_QT_PLUGIN_DIR}"
        ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR};PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}"
        TIMEOUT 30
    )
    set_tests_properties(RecordingControllerTest PROPERTIES TIMEOUT 90)
    set_tests_properties(RecordingSyntheticMp4Test PROPERTIES TIMEOUT 180)
endif()

if(WIN32 AND AIRPLAY_ENABLE_WINDOWS_QPA_TESTS)
    set_tests_properties(MainWindowTopmostFlickerTest PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_PLUGIN_PATH=${AIRPLAY_QT_PLUGIN_DIR}"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
    )
    set_tests_properties(MainWindowNativeAspectSizingTest PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_PLUGIN_PATH=${AIRPLAY_QT_PLUGIN_DIR}"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
    )
    set_tests_properties(MainWindowNativeLeftAspectSizingTest PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_PLUGIN_PATH=${AIRPLAY_QT_PLUGIN_DIR}"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
    )
    set_tests_properties(MainWindowSmokeTestNativeOverlayStacking PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_PLUGIN_PATH=${AIRPLAY_QT_PLUGIN_DIR}"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
    )
    set_tests_properties(MainWindowNativeFullscreenKeysTest MainWindowNativeFullscreenAspectTest MainWindowNativeFullscreenTopmostTest PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_PLUGIN_PATH=${AIRPLAY_QT_PLUGIN_DIR}"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
    )
endif()
add_executable(ToolbarVisibilityControllerTest app/ToolbarVisibilityControllerTest.cpp)
target_link_libraries(ToolbarVisibilityControllerTest PRIVATE airplay_app_lib Qt6::Test)
add_test(NAME ToolbarVisibilityControllerTest COMMAND ToolbarVisibilityControllerTest)
set_tests_properties(ToolbarVisibilityControllerTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${AIRPLAY_QT_PLUGIN_DIR}"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
)
add_test(NAME ToolbarVisibilityControllerHighDpiTest COMMAND ToolbarVisibilityControllerTest)
set_tests_properties(ToolbarVisibilityControllerHighDpiTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${AIRPLAY_QT_PLUGIN_DIR};QT_SCALE_FACTOR=2"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
)
if(WIN32 AND AIRPLAY_ENABLE_WINDOWS_QPA_TESTS)
    add_test(NAME ToolbarWidgetNativeCheckedColorsTest
        COMMAND ToolbarWidgetTest checkedButtonsHaveReadableFill)
    add_test(NAME ToolbarWidgetNativeCheckedColorsHighDpiTest
        COMMAND ToolbarWidgetTest checkedButtonsHaveReadableFill)
    set_tests_properties(ToolbarWidgetNativeCheckedColorsTest PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_PLUGIN_PATH=${AIRPLAY_QT_PLUGIN_DIR}"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
    )
    set_tests_properties(ToolbarWidgetNativeCheckedColorsHighDpiTest PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_PLUGIN_PATH=${AIRPLAY_QT_PLUGIN_DIR};QT_SCALE_FACTOR=2"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
    )
    # GUI-subsystem test output may be absent from CTest's captured streams.
    add_test(NAME MainWindowNativeToolbarHoverTest
        COMMAND MainWindowSmokeTest nativeToolbarCursorFallbackAndPopupFocus
            -o "${PROJECT_BINARY_DIR}/Testing/MainWindowNativeToolbarHoverTest.txt,txt")
    set_tests_properties(MainWindowNativeToolbarHoverTest PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_PLUGIN_PATH=${AIRPLAY_QT_PLUGIN_DIR}"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
        RUN_SERIAL TRUE
    )
endif()

# Only ON Windows tests own these harmless import/load regression fixtures.
if(WIN32 AND AIRPLAY_WITH_UXPLAY)
    add_library(DnssdExternalRuntimeFixture SHARED support/DnssdExternalRuntimeFixture.cpp)
    set_target_properties(DnssdExternalRuntimeFixture PROPERTIES PREFIX "" OUTPUT_NAME "dnssd" AUTOMOC OFF)
    add_library(DnssdTransitiveFixture SHARED support/DnssdTransitiveFixture.cpp)
    set_target_properties(DnssdTransitiveFixture PROPERTIES PREFIX "" AUTOMOC OFF)
    target_link_libraries(DnssdTransitiveFixture PRIVATE DnssdExternalRuntimeFixture)
    add_executable(DnssdDirectImportFixture support/DnssdImportFixture.cpp)
    target_link_libraries(DnssdDirectImportFixture PRIVATE DnssdExternalRuntimeFixture)
    add_executable(DnssdTransitiveImportFixture support/DnssdImportFixture.cpp)
    target_compile_definitions(DnssdTransitiveImportFixture PRIVATE DNSSD_TRANSITIVE_FIXTURE)
    target_link_libraries(DnssdTransitiveImportFixture PRIVATE DnssdTransitiveFixture)
    set_target_properties(DnssdDirectImportFixture DnssdTransitiveImportFixture PROPERTIES AUTOMOC OFF)
    add_executable(DnssdRuntimeProbe backend/DnssdRuntimeProbe.cpp)
    target_link_libraries(DnssdRuntimeProbe PRIVATE airplay_test_support Qt6::Test qmdnsengine)
    if(NOT AIRPLAY_POWERSHELL)
        message(FATAL_ERROR "Windows DNS-SD runtime acceptance requires PowerShell")
    endif()
    foreach(_mode Acceptance DirectImport TransitiveImport DynamicLoad)
        add_test(NAME DnssdRuntime${_mode}Test
            COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
                -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/DnssdRuntimeAcceptanceTest.ps1"
                -Executable $<TARGET_FILE:airplay_receiver>
                -ProbeExecutable $<TARGET_FILE:DnssdRuntimeProbe>
                -Objdump "${AIRPLAY_QT_BIN_DIR}/objdump.exe"
                -DependencyBinDirectory "${AIRPLAY_QT_BIN_DIR}"
                -FixtureExecutable "$<IF:$<STREQUAL:${_mode},TransitiveImport>,$<TARGET_FILE:DnssdTransitiveImportFixture>,$<TARGET_FILE:DnssdDirectImportFixture>>"
                -FixtureDll $<TARGET_FILE:DnssdExternalRuntimeFixture>
                -Mode ${_mode}
                -ReportDirectory "${PROJECT_BINARY_DIR}/test-reports/dnssd-runtime-acceptance/${_mode}"
        )
        set_tests_properties(DnssdRuntime${_mode}Test PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
            TIMEOUT 120 RUN_SERIAL TRUE)
        if(_mode STREQUAL "Acceptance")
            # The positive probe needs real UDP multicast. Import/load rejection
            # controls fail before publication and remain in the headless suite.
            set_property(TEST DnssdRuntime${_mode}Test APPEND PROPERTY LABELS network)
        endif()
    endforeach()
endif()

if(AIRPLAY_WITH_UXPLAY)
    add_executable(GStreamerCacheStorageTest platform/GStreamerCacheStorageTest.cpp)
    target_link_libraries(GStreamerCacheStorageTest PRIVATE airplay_app_lib Qt6::Test)
    set(AIRPLAY_CACHE_STORAGE_TEST_REPORT_DIRECTORY "${PROJECT_BINARY_DIR}/test-reports/cache-storage" CACHE PATH "Storage test evidence directory")
    file(MAKE_DIRECTORY "${AIRPLAY_CACHE_STORAGE_TEST_REPORT_DIRECTORY}")
    add_test(NAME GStreamerCacheStorageTest COMMAND GStreamerCacheStorageTest
        -o "${AIRPLAY_CACHE_STORAGE_TEST_REPORT_DIRECTORY}/storage-results.txt,txt")
    set_tests_properties(GStreamerCacheStorageTest PROPERTIES
        ENVIRONMENT "AIRPLAY_CACHE_STORAGE_TEST_RUNTIME=${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
        TIMEOUT 30 RUN_SERIAL TRUE)
endif()
if(WIN32 AND AIRPLAY_WITH_UXPLAY)
    add_executable(GStreamerCacheProcessFixture support/GStreamerCacheProcessFixture.cpp
        ../src/platform/GStreamerCacheProcess.cpp ../src/platform/GStreamerCacheProcess.h
        ../src/platform/FileSystemPath.cpp)
    target_include_directories(GStreamerCacheProcessFixture PRIVATE ../src)
    target_link_libraries(GStreamerCacheProcessFixture PRIVATE Qt6::Core)
    add_executable(GStreamerCacheProcessTest platform/GStreamerCacheProcessTest.cpp)
    target_link_libraries(GStreamerCacheProcessTest PRIVATE airplay_app_lib Qt6::Test)
    add_dependencies(GStreamerCacheProcessTest GStreamerCacheProcessFixture)
    set(AIRPLAY_CACHE_PROCESS_TEST_REPORT_DIRECTORY "${PROJECT_BINARY_DIR}/test-reports/cache-process" CACHE PATH "Process test evidence directory")
    file(MAKE_DIRECTORY "${AIRPLAY_CACHE_PROCESS_TEST_REPORT_DIRECTORY}")
    add_test(NAME GStreamerCacheProcessTest COMMAND GStreamerCacheProcessTest
        -o "${AIRPLAY_CACHE_PROCESS_TEST_REPORT_DIRECTORY}/task2-process-results.txt,txt")
    set_tests_properties(GStreamerCacheProcessTest PROPERTIES
        ENVIRONMENT "AIRPLAY_CACHE_PROCESS_TEST_RUNTIME=${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY};AIRPLAY_CACHE_PROCESS_TEST_REPORT=${AIRPLAY_CACHE_PROCESS_TEST_REPORT_DIRECTORY}"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}"
        TIMEOUT 120 RUN_SERIAL TRUE)
endif()
if(AIRPLAY_WITH_UXPLAY)
    add_executable(GStreamerStartupCacheTest platform/GStreamerStartupCacheTest.cpp)
    target_link_libraries(GStreamerStartupCacheTest PRIVATE airplay_app_lib Qt6::Test)
    set(AIRPLAY_CACHE_STARTUP_TEST_REPORT_DIRECTORY "${PROJECT_BINARY_DIR}/test-reports/cache-coordinator" CACHE PATH "Coordinator evidence directory")
    add_test(NAME GStreamerStartupCacheTest COMMAND GStreamerStartupCacheTest -o "${AIRPLAY_CACHE_STARTUP_TEST_REPORT_DIRECTORY}/task4-coordinator-results.txt,txt")
    set_tests_properties(GStreamerStartupCacheTest PROPERTIES ENVIRONMENT "AIRPLAY_CACHE_STARTUP_TEST_RUNTIME=${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY};AIRPLAY_CACHE_STARTUP_TEST_REPORT_DIRECTORY=${AIRPLAY_CACHE_STARTUP_TEST_REPORT_DIRECTORY}" ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}" TIMEOUT 120 RUN_SERIAL TRUE)
endif()

if(AIRPLAY_WITH_UXPLAY)
    add_executable(GStreamerStartupPresentationTest app/GStreamerStartupPresentationTest.cpp)
    target_link_libraries(GStreamerStartupPresentationTest PRIVATE airplay_app_lib Qt6::Test)
    add_test(NAME GStreamerStartupPresentationTest COMMAND GStreamerStartupPresentationTest -o "${AIRPLAY_STARTUP_GUI_REPORT_DIRECTORY}/GStreamerStartupPresentationTest.txt,txt")
    set_tests_properties(GStreamerStartupPresentationTest PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;AIRPLAY_CACHE_STARTUP_TEST_RUNTIME=${AIRPLAY_STARTUP_ACCEPTANCE_RUNTIME_DIRECTORY}" ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}" TIMEOUT 60 RUN_SERIAL TRUE)
endif()

add_executable(HiddenFileLeaseTest backend/HiddenFileLeaseTest.cpp ../src/platform/FileSystemPath.cpp)
target_include_directories(HiddenFileLeaseTest PRIVATE ../src)
target_link_libraries(HiddenFileLeaseTest PRIVATE Qt6::Core Qt6::Test)
add_test(NAME HiddenFileLeaseTest COMMAND HiddenFileLeaseTest)
set_tests_properties(HiddenFileLeaseTest PROPERTIES TIMEOUT 30 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}")

set(AIRPLAY_BOUNDARY_REPORT_DIRECTORY "${PROJECT_BINARY_DIR}/test-reports/path-lock-boundaries" CACHE PATH "File boundary evidence")
set_tests_properties(HiddenFileLeaseTest PROPERTIES ENVIRONMENT "AIRPLAY_BOUNDARY_RUNTIME=${AIRPLAY_BOUNDARY_REPORT_DIRECTORY}/runtime")
if(AIRPLAY_WITH_UXPLAY)
    pkg_check_modules(GST_FILE_APP REQUIRED IMPORTED_TARGET gstreamer-app-1.0)
    add_executable(GstFilePayloadTest backend/GstFilePayloadTest.cpp ../src/platform/FileSystemPath.cpp)
    target_include_directories(GstFilePayloadTest PRIVATE ../src)
    target_link_libraries(GstFilePayloadTest PRIVATE Qt6::Core PkgConfig::GST_FILE_APP)
    add_test(NAME GstFilePayloadTest COMMAND GstFilePayloadTest "${AIRPLAY_BOUNDARY_REPORT_DIRECTORY}/runtime")
    set_tests_properties(GstFilePayloadTest PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_GSTREAMER_BIN_DIR}")
endif()

add_executable(ReconnectVideoEvidenceTest diagnostics/ReconnectVideoEvidenceTest.cpp)
target_link_libraries(ReconnectVideoEvidenceTest PRIVATE airplay_test_support Qt6::Test)
add_test(NAME ReconnectVideoEvidenceTest COMMAND ReconnectVideoEvidenceTest)
set_tests_properties(ReconnectVideoEvidenceTest PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=offscreen" ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}")

if(AIRPLAY_WITH_UXPLAY)
    add_executable(UpstreamProtocolRegressionTest backend/UpstreamProtocolRegressionTest.cpp)
    target_link_libraries(UpstreamProtocolRegressionTest PRIVATE airplay_app_lib Qt6::Test Qt6::Network)
    target_include_directories(UpstreamProtocolRegressionTest PRIVATE "${PROJECT_SOURCE_DIR}/third_party/uxplay")
    add_test(NAME UpstreamProtocolRegressionTest COMMAND UpstreamProtocolRegressionTest)
    set_tests_properties(UpstreamProtocolRegressionTest PROPERTIES TIMEOUT 30
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AIRPLAY_QT_BIN_DIR}")
endif()

if(AIRPLAY_WITH_UXPLAY AND AIRPLAY_POWERSHELL)
    add_test(NAME PeDependencyIsolationTest
        COMMAND ${AIRPLAY_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/PeDependencyIsolationTest.ps1"
            -ProjectRoot "${PROJECT_SOURCE_DIR}")
endif()

# Derive desktop labels from the existing QPA definitions, without maintaining
# another list of native-window tests in the workflow.
get_property(_airplay_tests DIRECTORY PROPERTY TESTS)
foreach(_airplay_test IN LISTS _airplay_tests)
    get_test_property(${_airplay_test} ENVIRONMENT _airplay_test_environment)
    if("QT_QPA_PLATFORM=windows" IN_LIST _airplay_test_environment)
        set_property(TEST ${_airplay_test} APPEND PROPERTY LABELS windows-desktop)
    endif()
endforeach()
