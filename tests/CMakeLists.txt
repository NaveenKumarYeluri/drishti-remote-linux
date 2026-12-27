include(CTest)
find_package(Qt6 REQUIRED COMPONENTS Test)

add_executable(drishti_tests
    tst_crypto_protocol.cpp
)

target_link_libraries(drishti_tests PRIVATE drishti_core Qt6::Test Qt6::Network)
target_compile_options(drishti_tests PRIVATE -Wall -Wextra -Wpedantic)

add_test(NAME drishti_tests COMMAND drishti_tests)
set_tests_properties(drishti_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
