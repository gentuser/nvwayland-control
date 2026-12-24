cmake_minimum_required(VERSION 3.16)

add_executable(test_gpu_logic test_gpu_logic.cpp)
target_link_libraries(test_gpu_logic PRIVATE nvcore Qt6::Test)
add_test(NAME gpu_logic COMMAND test_gpu_logic)

add_executable(test_revert_confirm_dialog test_revert_confirm_dialog.cpp)
target_link_libraries(test_revert_confirm_dialog PRIVATE nvui Qt6::Test)
add_test(NAME revert_confirm_dialog COMMAND test_revert_confirm_dialog)
set_tests_properties(revert_confirm_dialog PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
