add_executable(openpgmpeer EXCLUDE_FROM_ALL openpgmpeer.c)
target_link_libraries(openpgmpeer PRIVATE OpenPGM)
z_add_tap_test(zmqpgmitest)
target_link_libraries(zmqpgmitest PRIVATE Zmq)
target_include_directories(zmqpgmitest PRIVATE ../src)
add_dependencies(zmqpgmitest ZmqPGM openpgmpeer)
z_set_tap_properties(zmqpgmitest PROPERTIES RUN_SERIAL TRUE
  ENVIRONMENT "ZMQ_MODULE=$<TARGET_FILE:ZmqPGM>;ZMQ_PEER=$<TARGET_FILE:openpgmpeer>")
