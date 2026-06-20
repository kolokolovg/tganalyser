cmake_minimum_required(VERSION 3.16)
project(tganalyser VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(APPLE)
  set(OPENSSL_ROOT_DIR /opt/homebrew/opt/openssl@3)
  list(APPEND CMAKE_PREFIX_PATH /opt/homebrew/opt/libpq)
  list(APPEND CMAKE_PREFIX_PATH /opt/homebrew/opt/freetype)
endif()

include(FetchContent)

FetchContent_Declare(
  nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)

FetchContent_Declare(
  tdlib
  GIT_REPOSITORY https://github.com/tdlib/td.git
  GIT_TAG a17f87c4cff7b90b278d12b91ba0614383aaee82
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(tdlib)

FetchContent_Declare(
  libharu
  GIT_REPOSITORY https://github.com/libharu/libharu.git
  GIT_TAG v2.4.4
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(libharu)

find_package(PostgreSQL REQUIRED)

add_executable(tganalyser
  src/main.cpp
  src/app.cpp
  src/client.cpp
  src/config.cpp
  src/db.cpp
  src/report.cpp
  src/pdf_generator.cpp
  src/path_utils.cpp
)

target_link_libraries(tganalyser PRIVATE
  tdjson_static
  hpdf
  nlohmann_json::nlohmann_json
  ${PostgreSQL_LIBRARIES}
)

target_include_directories(tganalyser PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${libharu_SOURCE_DIR}/include
  ${libharu_BINARY_DIR}/include
  ${PostgreSQL_INCLUDE_DIRS}
)

# Copy migrations directory next to the binary for development builds
add_custom_command(TARGET tganalyser POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory
  ${CMAKE_CURRENT_SOURCE_DIR}/migrations
  ${CMAKE_CURRENT_BINARY_DIR}/migrations
)
