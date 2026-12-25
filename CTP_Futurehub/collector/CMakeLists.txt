cmake_minimum_required(VERSION 3.16)

project(CTP_FuturesCollector LANGUAGES CXX)
include(CTest)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CTP_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../common/include" "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/../vendor/ctp/include")
set(CTP_LIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../vendor/ctp/lib")
set(DOLPHINDB_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../vendor/ddb" CACHE PATH "DolphinDB C++ API SDK root")

find_package(Threads REQUIRED)
add_library(ctp_md SHARED IMPORTED GLOBAL)
set_target_properties(ctp_md PROPERTIES
    IMPORTED_LOCATION "${CTP_LIB_DIR}/thostmduserapi_se.so"
    INTERFACE_INCLUDE_DIRECTORIES "${CTP_INCLUDE_DIR}"
)

find_path(DOLPHINDB_INCLUDE_DIR DolphinDB.h HINTS "${DOLPHINDB_SDK_ROOT}/include")
find_library(DOLPHINDB_API_LIBRARY NAMES DolphinDBAPI HINTS "${DOLPHINDB_SDK_ROOT}/lib")
if(NOT DOLPHINDB_INCLUDE_DIR OR NOT DOLPHINDB_API_LIBRARY)
    message(FATAL_ERROR "DolphinDB SDK required")
endif()
if(DOLPHINDB_INCLUDE_DIR AND DOLPHINDB_API_LIBRARY)
    add_executable(futures_collector src/collector_main.cpp ../common/src/DDBConfig.cpp)
    target_link_libraries(futures_collector PRIVATE snapshot_core ctp_md)
    set_target_properties(futures_collector PROPERTIES BUILD_RPATH "${CTP_LIB_DIR}")
    add_library(snapshot_core STATIC
        src/snapshot/SnapshotNormalizer.cpp
        src/storage/SnapshotWal.cpp
        src/storage/SnapshotWriter.cpp)
    target_include_directories(snapshot_core PUBLIC ${CTP_INCLUDE_DIR} "${DOLPHINDB_INCLUDE_DIR}")
    target_compile_definitions(snapshot_core PUBLIC FUTURES_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(snapshot_core PUBLIC "${DOLPHINDB_API_LIBRARY}" Threads::Threads)
    if(BUILD_TESTING)
        add_executable(snapshot_tests tests/snapshot_tests.cpp ../common/src/DDBConfig.cpp)
        target_compile_options(snapshot_tests PRIVATE -UNDEBUG)
        target_link_libraries(snapshot_tests PRIVATE snapshot_core)
        add_test(NAME snapshot_tests COMMAND snapshot_tests)
    endif()
endif()

if(TARGET snapshot_core)
    add_library(orderflow_core STATIC src/orderflow/Engine.cpp src/orderflow/Store.cpp src/orderflow/Live.cpp
        ../common/src/MarketTick.cpp ../common/src/FootprintCore.cpp ../common/src/MinuteBar.cpp)
    target_link_libraries(orderflow_core PUBLIC snapshot_core)
    target_link_libraries(futures_collector PRIVATE orderflow_core)
    add_executable(rebuild_orderflow src/orderflow/rebuild.cpp ../common/src/DDBConfig.cpp)
    target_link_libraries(rebuild_orderflow PRIVATE orderflow_core)
endif()
if(TARGET orderflow_core AND BUILD_TESTING)
    add_executable(orderflow_tests tests/orderflow_tests.cpp)
    target_compile_options(orderflow_tests PRIVATE -UNDEBUG)
    target_link_libraries(orderflow_tests PRIVATE orderflow_core)
    add_test(NAME orderflow_tests COMMAND orderflow_tests)
endif()
if(TARGET snapshot_core AND BUILD_TESTING)
    add_executable(stream_config_tests tests/stream_config_tests.cpp)
    target_link_libraries(stream_config_tests PRIVATE snapshot_core)
    target_compile_options(stream_config_tests PRIVATE -UNDEBUG)
    add_test(NAME stream_config_tests COMMAND stream_config_tests)
endif()
