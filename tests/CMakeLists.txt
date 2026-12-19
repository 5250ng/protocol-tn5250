find_package(OpenSSL REQUIRED)

# The test cases use assert to execute and check protocol operations.
if(MSVC)
    add_compile_options(/UNDEBUG)
else()
    add_compile_options(-UNDEBUG)
endif()
add_executable(test_ibmrseed test_ibmrseed.cpp)
target_link_libraries(test_ibmrseed PRIVATE tn5250 OpenSSL::Crypto)
add_test(NAME test_ibmrseed COMMAND test_ibmrseed)

add_executable(test_decoder test_decoder.cpp)
target_link_libraries(test_decoder PRIVATE tn5250)
add_test(NAME test_decoder COMMAND test_decoder)

add_executable(test_message test_message.cpp)
target_link_libraries(test_message PRIVATE tn5250)
add_test(NAME test_message COMMAND test_message)

add_executable(test_order_sf test_order_sf.cpp)
target_link_libraries(test_order_sf PRIVATE tn5250)
add_test(NAME test_order_sf COMMAND test_order_sf)

add_executable(test_order_soh test_order_soh.cpp)
target_link_libraries(test_order_soh PRIVATE tn5250)
add_test(NAME test_order_soh COMMAND test_order_soh)

add_executable(test_orders test_orders.cpp)
target_link_libraries(test_orders PRIVATE tn5250)
add_test(NAME test_orders COMMAND test_orders)

add_executable(test_protocol_handler test_protocol_handler.cpp)
target_link_libraries(test_protocol_handler PRIVATE tn5250)
add_test(NAME test_protocol_handler COMMAND test_protocol_handler)

add_executable(test_codepage test_codepage.cpp)
target_link_libraries(test_codepage PRIVATE tn5250)
add_test(NAME test_codepage COMMAND test_codepage)
