# Pure C++ transform geometry. No Qt, no document, no tiles: the same maths is
# used by the document transform session and by tests.
add_library(komapaint_transform STATIC
    TransformGeometry.h
    TransformGeometry.cpp
)
target_include_directories(komapaint_transform PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)
add_library(komapaint::transform ALIAS komapaint_transform)
