find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Core Test)

add_executable(tst_math
    tst_math.cpp
    ../src/math/biquad.cpp
    ../src/math/calibration.cpp
    ../src/math/integration_tree.cpp
    ../src/math/leq.cpp
    ../src/math/meter.cpp
    ../src/math/weighting.cpp
    ../src/remote/tcpreciever.cpp
)

target_include_directories(tst_math PRIVATE ../src)
target_link_libraries(tst_math PRIVATE
    Qt${QT_VERSION_MAJOR}::Core
    Qt${QT_VERSION_MAJOR}::Network
    Qt${QT_VERSION_MAJOR}::Test
)

if(OPENFORKMEASURE_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "AppleClang|Clang|GNU")
    target_compile_options(tst_math PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(tst_math PRIVATE -fsanitize=address,undefined)
endif()

add_test(NAME math COMMAND tst_math)
