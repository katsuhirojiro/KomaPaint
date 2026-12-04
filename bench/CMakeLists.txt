# Qt-free workload harnesses. They link the same core libraries the editor
# uses, so a number measured here is the cost of the real code path -- no
# reimplementation of the hot loops lives in this directory.
#
# Off by default: benchmarks are for measuring, not for every developer build,
# and CI only builds them to prove the harnesses still compile.
function(komapaint_add_bench NAME SOURCE)
    add_executable(${NAME} ${SOURCE})
    target_link_libraries(${NAME} PRIVATE komapaint::tile_data komapaint::drawing komapaint::material)
    target_include_directories(${NAME} PRIVATE ${CMAKE_SOURCE_DIR}/src)
    set_target_properties(${NAME} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bench/bin")
endfunction()

komapaint_add_bench(bench_compositing compositing_bench.cpp)
komapaint_add_bench(bench_brush brush_bench.cpp)
komapaint_add_bench(bench_material material_bench.cpp)
komapaint_add_bench(bench_material_pickup_compare material_pickup_compare.cpp)
komapaint_add_bench(bench_viewport viewport_bench.cpp)
komapaint_add_bench(bench_memory memory_bench.cpp)
komapaint_add_bench(bench_brush_dab brush_dab_bench.cpp)
komapaint_add_bench(bench_rotated_dab rotated_dab_bench.cpp)
komapaint_add_bench(bench_material_scale material_scale_bench.cpp)

komapaint_add_bench(bench_curve_geometry curve_geometry_bench.cpp)
komapaint_add_bench(bench_edge_coverage edge_coverage_bench.cpp)

komapaint_add_bench(bench_continuous_ink continuous_ink_bench.cpp)
komapaint_add_bench(bench_span_coverage span_coverage_bench.cpp)
komapaint_add_bench(bench_stroke_quality stroke_quality_bench.cpp)
target_link_libraries(bench_stroke_quality PRIVATE komapaint::input_core)
komapaint_add_bench(bench_adaptive_trajectory adaptive_trajectory_bench.cpp)
komapaint_add_bench(bench_journal_growth journal_growth_bench.cpp)
komapaint_add_bench(bench_stroke_record stroke_record_bench.cpp)
target_link_libraries(bench_stroke_record PRIVATE komapaint::input_core)
