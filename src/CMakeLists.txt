set(CMAKE_BUILD_TYPE Debug)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(REFACTOR_TOOL_LIB refactor_tool_lib)

add_library(${REFACTOR_TOOL_LIB} ${CMAKE_CURRENT_SOURCE_DIR}/RefactorTool.cpp)
target_include_directories(${REFACTOR_TOOL_LIB} PRIVATE ${CMAKE_SOURCE_DIR}/include)


add_executable(refactor_tool main.cpp)
# Configure include directories for 'plugin'
target_include_directories(
  refactor_tool
  PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/../include"
)

target_link_libraries(refactor_tool PRIVATE ${REFACTOR_TOOL_LIB} clangTooling clangBasic clangASTMatchers)