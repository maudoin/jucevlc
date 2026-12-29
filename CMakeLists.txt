cmake_minimum_required(VERSION 3.15)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Yes this suxx:
set(WINDOWS_KIT_VERS "10.0.22621.0")
set(WINDOWS_10_KIT_DIR "C:/Program Files (x86)/Windows Kits/10")

project(JuceVLC VERSION 0.9.7)

# we use inplace sources with a submodule
add_subdirectory(JUCE)

# we use lib extracted from dlls under windows
# and headers are retrieved from a submodule
add_library(libmpv SHARED IMPORTED)
set_target_properties(libmpv PROPERTIES
  IMPORTED_CONFIGURATIONS "Debug;Release"
  IMPORTED_IMPLIB "${CMAKE_SOURCE_DIR}/contrib/libmpv/lib64/libmpv-2.lib"
  INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/contrib/libmpv/lib64/include"
)

######## signer
#MakeCert" -pe -n "CN=MatthieuA" -b 12/12/2023 -e 01/01/2100 -ss my -sr currentuser -a sha256 -sky signature -len 2048 -r "matthieua.cer"
#MakeCert" -pe -n "CN=MatthieuA" -b 12/12/2023 -e 01/01/2100 -eku  1.3.6.1.5.5.7.3.3 -in "matthieua" -is my -ir currentuser -ss my -a sha256 -sky exchange  -sp "Microsoft RSA SChannel Cryptographic Provider" -sy 12 -len 2048 "matthieuasign.cer"

set(SIGN_CERT_FILE "${CMAKE_SOURCE_DIR}/MatthieuA.pfx")

find_program(SIGNTOOL
 signtool.exe
 PATHS
 "${WINDOWS_10_KIT_DIR}/bin/${WINDOWS_KIT_VERS}/x64"
)
mark_as_advanced(
  SIGNTOOL
)

function(code_sign_target_files SIGN_TGT_NAME)
  if (${SIGNTOOL} STREQUAL "SIGNTOOL-NOTFOUND")
    message("Missing signtool")
  else()
    if(DEFINED ENV{SIGN_PASSWORD})
        ADD_CUSTOM_COMMAND(
          DEPENDS ${SIGN_TGT_NAME}
          COMMAND $<IF:$<CONFIG:Release>,${SIGNTOOL},echo>
          ARGS $<$<CONFIG:Debug>:"Skipping signing"> sign /debug /a /f ${SIGN_CERT_FILE} /p $ENV{SIGN_PASSWORD} /fd sha256 /tr http://timestamp.digicert.com /td sha256 /v $<TARGET_FILE:${SIGN_TGT_NAME}>
          TARGET ${SIGN_TGT_NAME})
    else()
        message("define SIGN_PASSWORD env variable to sign the executable")
    endif()
  endif()
endfunction()

# Regenerate libmpv-2.lib from libmpv-2.dll via genlib.bat (64-bit).
# Run from contrib/libmpv/lib64/; requires dumpbin/lib in PATH (VS developer prompt).
# genlib.bat also runs dumpbin /DEPENDENTS on libmpv-2.dll, writing
# libmpv-2-dependents.txt next to the DLL (kept, not cleaned up).
# Note: genlib.bat deletes the intermediate .def/.exports/.exp after generating the .lib.
# DEPENDS on the OUTPUT file makes genlibmpv64 trigger the custom command
# when libmpv-2.lib is missing; src/CMakeLists.txt makes jucevlc depend on it.
add_custom_command(
  OUTPUT "${CMAKE_SOURCE_DIR}/contrib/libmpv/lib64/libmpv-2.lib"
  COMMAND ${CMAKE_SOURCE_DIR}/contrib/libmpv/lib64/genlib.bat libmpv-2.dll 64
  WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/contrib/libmpv/lib64"
  COMMENT "Generate libmpv-2.lib from libmpv-2.dll"
)
add_custom_target(genlibmpv64
  DEPENDS "${CMAKE_SOURCE_DIR}/contrib/libmpv/lib64/libmpv-2.lib"
  COMMENT "Generate libmpv-2.lib from libmpv-2.dll")

add_subdirectory(src)

