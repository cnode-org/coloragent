cmake_minimum_required(VERSION 3.20)

project(coloragent VERSION 0.1.0 LANGUAGES C CXX)

enable_testing()

set(OCL_DIGEST_BUILD_TESTS OFF CACHE BOOL "Build bundled digest tests" FORCE)
set(OCL_RESOURCE_BUILD_TESTS OFF CACHE BOOL "Build bundled resource tests" FORCE)
set(OCL_COLORAGENT_BUILD_TESTS ON CACHE BOOL "Build ColorAgent tests" FORCE)

add_subdirectory(third_party/foundation/digest)
add_subdirectory(third_party/foundation/resource)
add_subdirectory(third_party/foundation/coloragent)
