# Helper CMake script for optional Windows Authenticode signing (POST_BUILD).
#
# Invoked automatically by CMakeLists.txt only when -DARESTRIX_SIGN_BINARIES=ON.
# Certificate passwords are read exclusively from the ARESTRIX_SIGN_PFX_PASSWORD
# environment variable at build time and are never written to CMakeCache.txt.

if(NOT TARGET_FILE OR NOT EXISTS "${TARGET_FILE}")
  message(FATAL_ERROR "[sign] TARGET_FILE missing or does not exist: '${TARGET_FILE}'")
endif()

# Resolve configuration from explicit -D arguments with environment fallbacks.
if(NOT THUMBPRINT AND DEFINED ENV{ARESTRIX_SIGN_THUMBPRINT})
  set(THUMBPRINT "$ENV{ARESTRIX_SIGN_THUMBPRINT}")
endif()
if(NOT PFX_PATH AND DEFINED ENV{ARESTRIX_SIGN_PFX})
  set(PFX_PATH "$ENV{ARESTRIX_SIGN_PFX}")
endif()
if(NOT DEFINED TIMESTAMP_URL)
  if(DEFINED ENV{ARESTRIX_SIGN_TIMESTAMP_URL})
    set(TIMESTAMP_URL "$ENV{ARESTRIX_SIGN_TIMESTAMP_URL}")
  else()
    set(TIMESTAMP_URL "http://timestamp.digicert.com")
  endif()
endif()
if(NOT CERT_STORE)
  if(DEFINED ENV{ARESTRIX_SIGN_CERT_STORE} AND NOT "$ENV{ARESTRIX_SIGN_CERT_STORE}" STREQUAL "")
    set(CERT_STORE "$ENV{ARESTRIX_SIGN_CERT_STORE}")
  else()
    set(CERT_STORE "My")
  endif()
endif()
if(NOT DEFINED MACHINE_STORE)
  if(DEFINED ENV{ARESTRIX_SIGN_MACHINE_STORE})
    set(MACHINE_STORE "$ENV{ARESTRIX_SIGN_MACHINE_STORE}")
  else()
    set(MACHINE_STORE OFF)
  endif()
endif()
if(NOT DEFINED VERIFY)
  if(DEFINED ENV{ARESTRIX_SIGN_VERIFY})
    set(VERIFY "$ENV{ARESTRIX_SIGN_VERIFY}")
  else()
    set(VERIFY ON)
  endif()
endif()

# Locate signtool.exe if not explicitly provided.
if(NOT SIGNTOOL OR NOT EXISTS "${SIGNTOOL}")
  find_program(SIGNTOOL NAMES signtool signtool.exe)
endif()
if(NOT SIGNTOOL OR NOT EXISTS "${SIGNTOOL}")
  file(GLOB _winkits_candidates
    "C:/Program Files (x86)/Windows Kits/10/bin/*/x64/signtool.exe"
    "C:/Program Files/Windows Kits/10/bin/*/x64/signtool.exe"
  )
  if(_winkits_candidates)
    list(SORT _winkits_candidates ORDER DESCENDING)
    list(GET _winkits_candidates 0 SIGNTOOL)
  endif()
endif()
if(NOT SIGNTOOL OR NOT EXISTS "${SIGNTOOL}")
  message(FATAL_ERROR
    "[sign] signtool.exe not found. Install the Windows SDK (Signing Tools) or "
    "set -DARESTRIX_SIGNTOOL_EXECUTABLE=<path>.")
endif()

set(_sign_args sign /fd SHA256)

string(TOUPPER "${TIMESTAMP_URL}" _ts_upper)
if(TIMESTAMP_URL AND NOT _ts_upper STREQUAL "NONE")
  list(APPEND _sign_args /tr "${TIMESTAMP_URL}" /td SHA256)
endif()

if(THUMBPRINT)
  list(APPEND _sign_args /sha1 "${THUMBPRINT}" /s "${CERT_STORE}")
  if(MACHINE_STORE)
    list(APPEND _sign_args /sm)
  endif()
elseif(PFX_PATH)
  if(NOT EXISTS "${PFX_PATH}")
    message(FATAL_ERROR "[sign] PFX file not found: '${PFX_PATH}'")
  endif()
  list(APPEND _sign_args /f "${PFX_PATH}")
  if(DEFINED ENV{ARESTRIX_SIGN_PFX_PASSWORD} AND NOT "$ENV{ARESTRIX_SIGN_PFX_PASSWORD}" STREQUAL "")
    list(APPEND _sign_args /p "$ENV{ARESTRIX_SIGN_PFX_PASSWORD}")
  endif()
else()
  message(FATAL_ERROR
    "[sign] ARESTRIX_SIGN_BINARIES=ON requires ARESTRIX_SIGN_THUMBPRINT or "
    "ARESTRIX_SIGN_PFX (via CMake cache or environment variable).")
endif()

list(APPEND _sign_args "${TARGET_FILE}")

message(STATUS "[sign] Signing ${TARGET_FILE}")
execute_process(
  COMMAND "${SIGNTOOL}" ${_sign_args}
  RESULT_VARIABLE _sign_rc
  OUTPUT_VARIABLE _sign_out
  ERROR_VARIABLE _sign_err
)
if(NOT _sign_rc EQUAL 0)
  message(FATAL_ERROR
    "[sign] signtool failed for '${TARGET_FILE}' (exit ${_sign_rc}).\n"
    "${_sign_out}\n${_sign_err}")
endif()

if(VERIFY)
  execute_process(
    COMMAND "${SIGNTOOL}" verify /pa /v "${TARGET_FILE}"
    RESULT_VARIABLE _verify_rc
    OUTPUT_VARIABLE _verify_out
    ERROR_VARIABLE _verify_err
  )
  if(NOT _verify_rc EQUAL 0)
    message(FATAL_ERROR
      "[sign] signtool verify failed for '${TARGET_FILE}' (exit ${_verify_rc}). "
      "If using an internal test CA not yet trusted on this host, pass -DARESTRIX_SIGN_VERIFY=OFF.\n"
      "${_verify_out}\n${_verify_err}")
  endif()
endif()
