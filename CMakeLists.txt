cmake_minimum_required(VERSION 3.16)

project(cpp_task_ctp LANGUAGES CXX)
include(CTest)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CTP_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")
set(CTP_LIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib")
set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thrid_party/imgui")
set(IMPLOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thrid_party/implot/implot-master")
set(DOLPHINDB_SDK_ROOT "" CACHE PATH "DolphinDB C++ API SDK root")

find_package(Threads REQUIRED)
find_package(OpenGL REQUIRED)
find_package(glfw3 3.3 REQUIRED)

# Dear ImGui is vendored in the repository.  The OpenGL3 backend includes its
# own small OpenGL loader, so this target does not require GLAD or GLEW.
add_library(imgui STATIC
    "${IMGUI_DIR}/imgui.cpp"
    "${IMGUI_DIR}/imgui_draw.cpp"
    "${IMGUI_DIR}/imgui_tables.cpp"
    "${IMGUI_DIR}/imgui_widgets.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_glfw.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp"
)

target_include_directories(imgui PUBLIC
    "${IMGUI_DIR}"
    "${IMGUI_DIR}/backends"
)

target_link_libraries(imgui PUBLIC
    glfw
    OpenGL::GL
)

# ImPlot uses Dear ImGui for real-time plots. Keep it as a separate target so
# non-chart UI code can continue to depend on imgui alone.
add_library(implot STATIC
    "${IMPLOT_DIR}/implot.cpp"
    "${IMPLOT_DIR}/implot_items.cpp"
)

target_include_directories(implot PUBLIC
    "${IMPLOT_DIR}"
)

target_link_libraries(implot PUBLIC
    imgui
)

add_library(ctp_md SHARED IMPORTED GLOBAL)
set_target_properties(ctp_md PROPERTIES
    IMPORTED_LOCATION "${CTP_LIB_DIR}/thostmduserapi_se.so"
    INTERFACE_INCLUDE_DIRECTORIES "${CTP_INCLUDE_DIR}"
)

add_library(ctp_trader SHARED IMPORTED GLOBAL)
set_target_properties(ctp_trader PROPERTIES
    IMPORTED_LOCATION "${CTP_LIB_DIR}/thosttraderapi_se.so"
    INTERFACE_INCLUDE_DIRECTORIES "${CTP_INCLUDE_DIR}"
)

add_executable(cpp_task_ctp
    src/main.cpp
    src/gui/GUI_app.cpp
    src/gui/BasePanel.cpp
    src/gui/PlotAxis.cpp
    src/gui/PanelManager.cpp
    src/gui/panels/mkt_panel.cpp
    src/gui/panels/chart_panel.cpp
    src/gui/panels/spread_panel.cpp
    src/mdspi.cpp
    src/tdspi.cpp
    src/DataBuffer.cpp
    src/indicator.cpp
    src/MarketTick.cpp
    src/MinuteBar.cpp
    src/MinuteBarService.cpp
    src/VolumeProfile.cpp
    src/VolumeProfileService.cpp
    src/FootprintCore.cpp
    src/FootprintService.cpp
    src/InstrumentMetadata.cpp
    src/RuntimeMetrics.cpp
    src/StrategyWorker.cpp
    src/DDBConfig.cpp
    src/DDBInitializer.cpp
    src/DDBWriter.cpp
    src/MarketDataViewService.cpp
    src/TickWal.cpp
    include/app_config.h
    include/DataBuffer.h
    include/gui/GUI_APP.h
    include/gui/GuiConfig.h
    include/gui/IPanel.h
    include/gui/BasePanel.h
    include/gui/PlotAxis.h
    include/gui/PanelManager.h
    include/gui/panels/MarketPanel.h
    include/gui/panels/ChartPanel.h
    include/gui/panels/SpreadPanel.h
    include/indicator.h
    include/mdspi.h
    include/tdspi.h
    include/MarketTick.h
    include/MinuteBar.h
    include/MinuteBarService.h
    include/VolumeProfile.h
    include/VolumeProfileService.h
    include/FootprintCore.h
    include/FootprintService.h
    include/InstrumentMetadata.h
    include/SpscRingBuffer.h
    include/RuntimeMetrics.h
    include/StrategyWorker.h
    include/DDBConfig.h
    include/DDBInitializer.h
    include/DDBWriter.h
    include/MarketDataViewService.h
    include/TickWal.h
)

target_include_directories(cpp_task_ctp PRIVATE
    "${CTP_INCLUDE_DIR}"
)

target_compile_definitions(cpp_task_ctp PRIVATE
    PROJECT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(cpp_task_ctp PRIVATE
    ctp_md
    ctp_trader
    implot
    Threads::Threads
    ${CMAKE_DL_LIBS}
    rt
)

# DolphinDB C++ SDK 是可选依赖：存在时启用真实旁路，否则编译降级实现。
find_path(DOLPHINDB_INCLUDE_DIR DolphinDB.h HINTS "${DOLPHINDB_SDK_ROOT}/include")
find_library(DOLPHINDB_API_LIBRARY NAMES DolphinDBAPI HINTS "${DOLPHINDB_SDK_ROOT}/lib")
if(DOLPHINDB_INCLUDE_DIR AND DOLPHINDB_API_LIBRARY)
    target_include_directories(cpp_task_ctp PRIVATE "${DOLPHINDB_INCLUDE_DIR}")
    target_link_libraries(cpp_task_ctp PRIVATE "${DOLPHINDB_API_LIBRARY}")
    target_compile_definitions(cpp_task_ctp PRIVATE CTP_HAS_DDB_API=1)
else()
    message(WARNING "DolphinDB C++ SDK not found; building with the non-blocking degraded sidecar")
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_link_options(cpp_task_ctp PRIVATE "LINKER:--no-as-needed")
endif()

if(BUILD_TESTING)
    add_executable(core_tests tests/core_tests.cpp src/MarketTick.cpp src/MinuteBar.cpp src/indicator.cpp)
    target_include_directories(core_tests PRIVATE "${CTP_INCLUDE_DIR}")
    target_link_libraries(core_tests PRIVATE Threads::Threads)
    add_test(NAME core_tests COMMAND core_tests)

    add_executable(ddb_initialization_tests
        tests/ddb_initialization_tests.cpp
        src/DDBConfig.cpp
        src/DDBInitializer.cpp
    )
    target_include_directories(ddb_initialization_tests PRIVATE "${CTP_INCLUDE_DIR}")
    add_test(NAME ddb_initialization_tests COMMAND ddb_initialization_tests)

    add_executable(market_data_view_tests
        tests/market_data_view_tests.cpp
        src/MarketDataViewService.cpp
        src/MinuteBar.cpp
        src/DataBuffer.cpp
    )
    target_include_directories(market_data_view_tests PRIVATE "${CTP_INCLUDE_DIR}")
    target_link_libraries(market_data_view_tests PRIVATE Threads::Threads)
    add_test(NAME market_data_view_tests COMMAND market_data_view_tests)

    add_executable(minute_bar_tests
        tests/minute_bar_tests.cpp
        src/MinuteBar.cpp
        src/MinuteBarService.cpp
        src/MarketDataViewService.cpp
        src/DataBuffer.cpp)
    target_include_directories(minute_bar_tests PRIVATE "${CTP_INCLUDE_DIR}")
    target_link_libraries(minute_bar_tests PRIVATE Threads::Threads)
    add_test(NAME minute_bar_tests COMMAND minute_bar_tests)

    add_executable(volume_profile_tests
        tests/volume_profile_tests.cpp
        src/VolumeProfile.cpp
        src/MinuteBar.cpp
        src/InstrumentMetadata.cpp)
    target_include_directories(volume_profile_tests PRIVATE "${CTP_INCLUDE_DIR}")
    add_test(NAME volume_profile_tests COMMAND volume_profile_tests)

    add_executable(footprint_core_tests tests/footprint_core_tests.cpp
        src/FootprintCore.cpp src/MinuteBar.cpp)
    target_include_directories(footprint_core_tests PRIVATE "${CTP_INCLUDE_DIR}")
    add_test(NAME footprint_core_tests COMMAND footprint_core_tests)

    if(DOLPHINDB_INCLUDE_DIR AND DOLPHINDB_API_LIBRARY)
        add_executable(market_data_view_integration_tests
            tests/market_data_view_integration_tests.cpp
            src/MarketDataViewService.cpp
            src/MinuteBar.cpp
            src/DataBuffer.cpp
        )
        target_include_directories(market_data_view_integration_tests PRIVATE
            "${CTP_INCLUDE_DIR}" "${DOLPHINDB_INCLUDE_DIR}")
        target_compile_definitions(market_data_view_integration_tests PRIVATE CTP_HAS_DDB_API=1)
        target_link_libraries(market_data_view_integration_tests PRIVATE
            "${DOLPHINDB_API_LIBRARY}" Threads::Threads)
        add_test(NAME market_data_view_integration_tests
            COMMAND market_data_view_integration_tests)
        set_tests_properties(market_data_view_integration_tests PROPERTIES
            SKIP_RETURN_CODE 77)
    endif()

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME ddb_integration_test
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/ddb_integration_test.py")
        set_tests_properties(ddb_integration_test PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()

add_custom_command(TARGET cpp_task_ctp PRE_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/flow/marketflow"
        "${CMAKE_CURRENT_SOURCE_DIR}/flow/tradeflow"
)

set_target_properties(cpp_task_ctp PROPERTIES
    BUILD_RPATH "${CTP_LIB_DIR}"
    INSTALL_RPATH "$ORIGIN/../lib"
)
