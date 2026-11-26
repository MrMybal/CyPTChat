# Some localized Windows CMake distributions decode UTF-8 compiler identification output as OEM.
# Correct the mojibake only; leave normal/English toolchains unchanged so Ninja tracks header edits.
if(MSVC)
    foreach(var CMAKE_CL_SHOWINCLUDES_PREFIX CMAKE_C_CL_SHOWINCLUDES_PREFIX CMAKE_CXX_CL_SHOWINCLUDES_PREFIX)
        if(DEFINED ${var})
            string(REPLACE "┬á" " " ${var} "${${var}}")
        endif()
    endforeach()
endif()
