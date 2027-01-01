# A small program that plays every external program the tests need.
add_executable(b2op_test_helper helper/helper.cpp)
target_link_libraries(b2op_test_helper PRIVATE b2op_warnings nlohmann_json::nlohmann_json)

add_library(b2op_test_support_lib STATIC support/TestSupport.cpp)
target_include_directories(b2op_test_support_lib PUBLIC support)
target_link_libraries(b2op_test_support_lib PUBLIC b2op_base PRIVATE b2op_warnings)
add_dependencies(b2op_test_support_lib b2op_test_helper)
# With doctest's main().
add_library(b2op_test_support STATIC support/main.cpp)
target_link_libraries(b2op_test_support PUBLIC doctest::doctest b2op_test_support_lib)

# Pictures compared with stored ones.
add_library(b2op_picture_test_support STATIC support/Picture.cpp)
target_link_libraries(b2op_picture_test_support PUBLIC b2op_base b2op_test_support_lib PRIVATE b2op_warnings fmt::fmt)
target_include_directories(b2op_picture_test_support PUBLIC support)
target_compile_definitions(b2op_picture_test_support PRIVATE B2OP_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

# ImGui without a window, and pictures of it.
add_library(b2op_ui_test_support STATIC support/UiHarness.cpp)
target_link_libraries(b2op_ui_test_support PUBLIC b2op_ui b2op_picture_test_support b2op_test_support_lib PRIVATE b2op_warnings)
target_include_directories(b2op_ui_test_support PUBLIC support)
target_compile_definitions(b2op_ui_test_support PRIVATE B2OP_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
add_dependencies(b2op_ui_test_support b2op_stage_resources)

add_subdirectory(benchmark)
add_subdirectory(hardware)
add_subdirectory(screenshots)
add_subdirectory(guide-pictures)

b2op_add_test(base
    SOURCES
        base/EnvironmentTest.cpp
        base/FilesTest.cpp
        base/HttpTest.cpp
        base/JsonTest.cpp
        base/LogTest.cpp
        base/MainQueueTest.cpp
        base/PathsTest.cpp
        base/ProcessTest.cpp
        base/StringsTest.cpp
        base/ToolLocatorTest.cpp
        base/VersionTest.cpp
    DEPENDS b2op_base)
# For private headers of the module under test.
target_include_directories(b2op_test_base PRIVATE "${CMAKE_SOURCE_DIR}/src/base")

b2op_add_test(i18n
    SOURCES i18n/LanguagesTest.cpp i18n/RichTextTest.cpp i18n/TranslationsTest.cpp
    DEPENDS b2op_i18n)
add_dependencies(b2op_test_i18n b2op_stage_resources)
target_compile_definitions(b2op_test_i18n PRIVATE B2OP_SOURCE_DIR="${CMAKE_SOURCE_DIR}/src")

b2op_add_test(undo SOURCES undo/StoreTest.cpp DEPENDS b2op_undo)

b2op_add_test(lsp
    SOURCES lsp/ClientTest.cpp lsp/ServiceTest.cpp lsp/TextTest.cpp
    DEPENDS b2op_lsp)
target_compile_definitions(b2op_test_lsp PRIVATE B2OP_SOURCE_DIR="${CMAKE_SOURCE_DIR}/src")

b2op_add_test(python
    SOURCES python/ParserTest.cpp python/TokenizerTest.cpp
    DEPENDS b2op_python)
target_compile_definitions(b2op_test_python PRIVATE B2OP_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

b2op_add_test(docs
    SOURCES docs/DocsTest.cpp docs/ExamplesTest.cpp docs/MarkdownTest.cpp docs/SearchTest.cpp
    DEPENDS b2op_docs)
add_dependencies(b2op_test_docs b2op_stage_resources)
target_compile_definitions(b2op_test_docs PRIVATE B2OP_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

b2op_add_test(scene
    SOURCES scene/EditTest.cpp scene/ImagesTest.cpp scene/SceneTest.cpp
    DEPENDS b2op_scene)
target_compile_definitions(b2op_test_scene PRIVATE B2OP_SOURCE_DIR="${CMAKE_SOURCE_DIR}" B2OP_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

b2op_add_test(imaging
    SOURCES imaging/ImagingTest.cpp
    DEPENDS b2op_imaging b2op::stb_image_write)

b2op_add_test(remote
    SOURCES remote/EditTest.cpp remote/InputsTest.cpp remote/LayoutTest.cpp remote/SessionsTest.cpp
    DEPENDS b2op_remote)
target_compile_definitions(b2op_test_remote PRIVATE B2OP_SOURCE_DIR="${CMAKE_SOURCE_DIR}" B2OP_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

b2op_add_test(preview
    SOURCES preview/PreviewTest.cpp
    DEPENDS b2op_preview b2op_picture_test_support b2op::stb_image)
target_compile_definitions(b2op_test_preview PRIVATE B2OP_SOURCE_DIR="${CMAKE_SOURCE_DIR}" B2OP_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

b2op_add_test(setup
    SOURCES setup/SetupTest.cpp
    DEPENDS b2op_setup)
add_dependencies(b2op_test_setup b2op_stage_resources)

b2op_add_test(settings
    SOURCES settings/SettingsTest.cpp
    DEPENDS b2op_settings)

set(_device_tests)
if(NOT WIN32)
    list(APPEND _device_tests device/BluetoothLinuxTest.cpp device/SerialLinuxTest.cpp)
endif()
b2op_add_test(device
    SOURCES
        ${_device_tests}
        device/ConsoleLogTest.cpp
        device/DeviceManagerTest.cpp
        device/HubClientTest.cpp
        device/ProtocolTest.cpp
        device/ReconnectTest.cpp
    DEPENDS b2op_device)
add_dependencies(b2op_test_device b2op_stage_resources)
target_compile_definitions(b2op_test_device PRIVATE B2OP_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

b2op_add_test(hwtest
    SOURCES
        hwtest/ApiNamesTest.cpp
        hwtest/HardwareTestsTest.cpp
    DEPENDS b2op_hwtest)
add_dependencies(b2op_test_hwtest b2op_stage_resources)

b2op_add_test(ui
    SOURCES
        ui/BlockCanvasTest.cpp
        ui/CanvasViewTest.cpp
        ui/CodeEditorTest.cpp
        ui/CommandsTest.cpp
        ui/DevicePanelsTest.cpp
        ui/DialogsTest.cpp
        ui/DocViewTest.cpp
        ui/FramePacerTest.cpp
        ui/HardwareTestDialogTest.cpp
        ui/HelpTest.cpp
        ui/HoverPopupTest.cpp
        ui/MainUiTest.cpp
        ui/MainWindowTest.cpp
        ui/ProjectPanelsTest.cpp
        ui/RasterizerTest.cpp
        ui/ShellModelTest.cpp
        ui/WidgetsTest.cpp
    DEPENDS b2op_ui b2op_ui_test_support)
target_include_directories(b2op_test_ui PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/ui")
target_compile_definitions(b2op_test_ui PRIVATE B2OP_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

b2op_add_test(app
    SOURCES app/ApplicationTest.cpp app/CommandLineTest.cpp
    DEPENDS b2op_app)
add_dependencies(b2op_test_app b2op_stage_resources b2op-hub-editor)

# The version the web app exported must be the one CMake read.
add_test(NAME program_version COMMAND b2op-hub-editor --version)
string(REPLACE "." "\\." _version_pattern "${B2OP_VERSION}")
set_tests_properties(program_version PROPERTIES PASS_REGULAR_EXPRESSION "b2op-hub-editor ${_version_pattern}")
add_test(NAME program_unknown_argument COMMAND b2op-hub-editor --nonsense)
set_tests_properties(program_unknown_argument PROPERTIES WILL_FAIL ON)

b2op_add_test(project
    SOURCES
        project/FolderTest.cpp
        project/ManifestTest.cpp
        project/ProjectTest.cpp
        project/WebCompatTest.cpp
        project/WorkbenchTest.cpp
    DEPENDS b2op_project b2op::miniz)
add_dependencies(b2op_test_project b2op_stage_resources)
target_compile_definitions(b2op_test_project PRIVATE B2OP_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

b2op_add_test(programs
    SOURCES programs/ProgramsTest.cpp
    DEPENDS b2op_programs)
target_compile_definitions(b2op_test_programs PRIVATE B2OP_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

b2op_add_test(run
    SOURCES run/RunnerTest.cpp
    DEPENDS b2op_run)
add_dependencies(b2op_test_run b2op_stage_resources)

b2op_add_test(blocks
    SOURCES blocks/ActionsTest.cpp blocks/BlocksTestSupport.cpp blocks/CodegenTest.cpp blocks/ToBlocksTest.cpp blocks/EditTest.cpp blocks/LayoutTest.cpp blocks/LibraryTest.cpp blocks/SerializeTest.cpp blocks/ShapesTest.cpp blocks/ToolboxTest.cpp
    DEPENDS b2op_blocks)
target_include_directories(b2op_test_blocks PRIVATE "${CMAKE_SOURCE_DIR}/src/blocks" "${CMAKE_CURRENT_SOURCE_DIR}/blocks")
target_compile_definitions(b2op_test_blocks PRIVATE B2OP_SOURCE_DIR="${CMAKE_SOURCE_DIR}" B2OP_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

b2op_add_test(live
    SOURCES live/BridgeTest.cpp live/LiveRunsTest.cpp live/LiveSetup.h live/ShimsTest.cpp
    DEPENDS b2op_live b2op_run)
target_compile_definitions(b2op_test_live PRIVATE B2OP_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

b2op_add_test(firmware
    SOURCES firmware/FirmwareTest.cpp firmware/UpdaterTest.cpp
    DEPENDS b2op_firmware)
target_compile_definitions(b2op_test_firmware PRIVATE B2OP_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_dependencies(b2op_test_firmware b2op_test_helper)
