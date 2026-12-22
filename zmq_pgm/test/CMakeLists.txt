z_add_tap_test(ZmqPGMTest)
target_link_libraries(ZmqPGMTest PRIVATE Zmq)
add_dependencies(ZmqPGMTest ZmqPGM)
z_set_tap_properties(ZmqPGMTest PROPERTIES ENVIRONMENT "ZMQ_MODULE=$<TARGET_FILE:ZmqPGM>")
