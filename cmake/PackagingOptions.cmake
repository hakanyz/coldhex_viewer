# Read by cpack once for each generator.
if(CPACK_GENERATOR STREQUAL "INNOSETUP")
    string(APPEND CPACK_PACKAGE_FILE_NAME "-setup")
endif()
