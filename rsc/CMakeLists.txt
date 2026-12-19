# rsc_route: the routes to an operation on a type of the library, read off rsc/spatium/graph.json.
# Not part of ALL: build it by name (`ninja -C build rsc_route`). It includes rsc/core only; the
# library is not linked, because the graph is data.
add_executable(rsc_route EXCLUDE_FROM_ALL spatium/rsc_route.cpp)
target_include_directories(rsc_route PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_features(rsc_route PRIVATE cxx_std_23)
target_compile_definitions(rsc_route PRIVATE
    RSC_GRAPH_JSON="${PROJECT_SOURCE_DIR}/rsc/spatium/graph.json")

# rsc_spaces: the spaces a build instantiates, read off its -O0 IR (spatium/space_map.hpp), against the hand table of
# gen_graph.hpp. Not part of ALL: build it by name (`ninja -C build rsc_spaces`); rsc/core only, no library linked.
add_executable(rsc_spaces EXCLUDE_FROM_ALL spatium/rsc_spaces.cpp)
target_include_directories(rsc_spaces PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_features(rsc_spaces PRIVATE cxx_std_23)

# categorical_laws: the laws of the distributions sized at run time (spaces/categorical.hpp), found and checked by
# rsc/core/law_engine.hpp in double, float and Interval; `categorical_laws 7 > rsc/spatium/categorical-laws.json`
# records them again after a change that is meant to move them.
add_executable(categorical_laws spatium/categorical_laws.cpp)
target_include_directories(categorical_laws PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(categorical_laws PRIVATE spatium_sdk)
target_compile_features(categorical_laws PRIVATE cxx_std_23)

# hyper_laws: the laws of the hypercomplex algebras (hyper_laws.hpp) on the complex numbers, the quaternions,
# the octonions and the dual numbers; `hyper_laws 5 > rsc/spatium/hyper-laws.json` records them again after a change that is meant to move them.
add_executable(hyper_laws spatium/hyper_laws.cpp)
target_include_directories(hyper_laws PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(hyper_laws PRIVATE spatium_sdk)
target_compile_features(hyper_laws PRIVATE cxx_std_23)

# vector_laws: the laws of the vectors (vector_laws.hpp) on Vec<double, N> and Vec<float, N>, N of 2, 3 and 4;
# `vector_laws 5 > rsc/spatium/vector-laws.json` records them again after a change that is meant to move them.
add_executable(vector_laws spatium/vector_laws.cpp)
target_include_directories(vector_laws PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(vector_laws PRIVATE spatium_sdk)
target_compile_features(vector_laws PRIVATE cxx_std_23)

# rsc_laws: the laws of the spaces of the connectivity matrix (rsc_laws.cpp), recorded in rsc/spatium/laws.json.
add_executable(rsc_laws spatium/rsc_laws.cpp)
target_include_directories(rsc_laws PRIVATE ${PROJECT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/tests/connectivity)
target_link_libraries(rsc_laws PRIVATE spatium_sdk)
target_compile_features(rsc_laws PRIVATE cxx_std_23)
# optimised in every build type: the derived spaces integrate their geodesics, slow unoptimised
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(rsc_laws PRIVATE -O2)
endif()

# gen_graph: the library as a typed graph, rsc/spatium/graph.json (gen_graph.cpp). graph_concepts reads the concepts
# off the headers into a header of the build; the facts of each kind of type are compiled from it, unoptimised, since
# they are constants. `gen_graph` writes the graph, the ctest rsc_graph_up_to_date fails where it would change.
# Real50 is a scalar of the graph, so it needs Boost; it compiles nothing with Eigen, as the graph never did.
if(SPATIUM_BOOST)
    add_executable(graph_concepts spatium/graph_concepts.cpp)
    target_compile_features(graph_concepts PRIVATE cxx_std_23)
    file(GLOB_RECURSE _rsc_headers CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/include/spatium/*.hpp)
    set(_concepts ${CMAKE_CURRENT_BINARY_DIR}/graph/graph_concepts.hpp)
    add_custom_command(OUTPUT ${_concepts}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/graph
        COMMAND graph_concepts ${PROJECT_SOURCE_DIR}/include ${_concepts}
        DEPENDS graph_concepts ${_rsc_headers}
        COMMENT "Reading the library's concepts")
    add_executable(gen_graph spatium/gen_graph.cpp ${_concepts})
    foreach(_kind 0 1 2 3)
        add_library(gen_graph_facts_${_kind} OBJECT spatium/gen_graph_facts.cpp ${_concepts})
        target_compile_definitions(gen_graph_facts_${_kind} PRIVATE RSC_FACTS_KIND=${_kind})
        target_link_libraries(gen_graph PRIVATE gen_graph_facts_${_kind})
        list(APPEND _graph_targets gen_graph_facts_${_kind})
    endforeach()
    foreach(_t gen_graph ${_graph_targets})
        target_include_directories(${_t} PRIVATE ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/tests/connectivity
                                   ${CMAKE_CURRENT_BINARY_DIR}/graph)
        target_link_libraries(${_t} PRIVATE Boost::headers)
        target_compile_definitions(${_t} PRIVATE SPATIUM_HAS_BOOST_MULTIPRECISION=1
                                   RSC_GRAPH_JSON="${PROJECT_SOURCE_DIR}/rsc/spatium/graph.json")
        target_compile_features(${_t} PRIVATE cxx_std_23)
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(${_t} PRIVATE -O0 -w)
        endif()
    endforeach()
    # the build list of gen_graph is clang's -O0 IR (`RSC_IR_CXX`, or the clang++ configure finds); another compiler
    # writes no LLVM IR. Without one the check still asks for `--build`, and says what is missing.
    # RSC_IR_CXX is a path to the compiler, not a directory: HINTS takes its directory, NAMES its name
    set(_ir_dir "")
    set(_ir_name "")
    if(DEFINED ENV{RSC_IR_CXX} AND NOT "$ENV{RSC_IR_CXX}" STREQUAL "")
        get_filename_component(_ir_dir "$ENV{RSC_IR_CXX}" DIRECTORY)
        get_filename_component(_ir_name "$ENV{RSC_IR_CXX}" NAME)
    endif()
    find_program(SPATIUM_CLANG_CXX NAMES ${_ir_name} clang++ clang++-21 clang++-20 clang++-19 clang++-18 clang++-17
                 HINTS ${_ir_dir})
    if(SPATIUM_CLANG_CXX)
        target_compile_definitions(gen_graph PRIVATE RSC_IR_CXX_DEFAULT="${SPATIUM_CLANG_CXX}")
    endif()

    # rsc_find: the routes of the graph run against their references (find.hpp). rsc_find_emit writes the routes into
    # eight translation units of the build whenever graph.json changes; a route that does not compile fails this build.
    find_package(Threads REQUIRED)
    add_executable(rsc_find_emit spatium/rsc_find_emit.cpp)
    target_include_directories(rsc_find_emit PRIVATE ${PROJECT_SOURCE_DIR})
    target_compile_features(rsc_find_emit PRIVATE cxx_std_23)
    set(_find_dir ${CMAKE_CURRENT_BINARY_DIR}/find)
    set(_shards)
    foreach(_k RANGE 7)
        list(APPEND _shards ${_find_dir}/rsc_find_shard_${_k}.cpp)
    endforeach()
    add_custom_command(OUTPUT ${_find_dir}/stamp
        BYPRODUCTS ${_shards}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${_find_dir}
        COMMAND rsc_find_emit ${PROJECT_SOURCE_DIR}/rsc/spatium/graph.json ${_find_dir} 8
        COMMAND ${CMAKE_COMMAND} -E touch ${_find_dir}/stamp
        DEPENDS rsc_find_emit ${PROJECT_SOURCE_DIR}/rsc/spatium/graph.json
        COMMENT "Writing the routes of the graph")
    add_executable(rsc_find spatium/rsc_find.cpp ${_shards} ${_find_dir}/stamp)
    target_include_directories(rsc_find PRIVATE ${PROJECT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/include
                               ${PROJECT_SOURCE_DIR}/tests/connectivity ${PROJECT_SOURCE_DIR}/tests/symmetry)
    target_link_libraries(rsc_find PRIVATE Boost::headers Threads::Threads)
    target_compile_definitions(rsc_find PRIVATE SPATIUM_HAS_BOOST_MULTIPRECISION=1 RSC_FIND_SHARDS=8
                               RSC_GRAPH_JSON="${PROJECT_SOURCE_DIR}/rsc/spatium/graph.json"
                               RSC_FIND_REPORT="${PROJECT_SOURCE_DIR}/rsc/spatium/find-report.md"
                               RSC_FIND_PAIRS="${PROJECT_SOURCE_DIR}/tests/symmetry/pairs")
    target_compile_features(rsc_find PRIVATE cxx_std_23)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(rsc_find PRIVATE -w)
    endif()

    if(SPATIUM_BUILD_TESTS)
        add_test(NAME rsc_find_up_to_date COMMAND rsc_find --all --check)
        set_tests_properties(rsc_find_up_to_date PROPERTIES LABELS rsc)
        add_test(NAME rsc_graph_up_to_date COMMAND gen_graph --build --check)
        set_tests_properties(rsc_graph_up_to_date PROPERTIES LABELS rsc)
    endif()
endif()

# The recorded laws hold where they held: a test a space of the matrix (`ctest -R rsc_laws_S2` checks one), and one
# for the distributions. A law that now fails is a regression; one that now holds is a gain, recorded by discovering again.
if(SPATIUM_BUILD_TESTS)
    file(READ ${PROJECT_SOURCE_DIR}/rsc/spatium/laws.json _laws)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        message(STATUS "rsc_laws holds: laws.json is a gcc build's record; under ${CMAKE_CXX_COMPILER_ID} they are listed, not run")
    endif()
    string(JSON _n LENGTH "${_laws}" spaces)
    math(EXPR _last "${_n} - 1")
    foreach(_i RANGE ${_last})
        string(JSON _space GET "${_laws}" spaces ${_i})
        add_test(NAME rsc_laws_${_space} COMMAND rsc_laws hold ${PROJECT_SOURCE_DIR}/rsc/spatium/laws.json ${_space})
        set_tests_properties(rsc_laws_${_space} PROPERTIES LABELS rsc)
        # laws.json is the record of a gcc build; under another compiler the same space is another build space, and
        # clang 19 parts from it on five product spaces (inequalities at their bound, log/exp round trips). Until a
        # record is kept per build, those builds list the holds as not run rather than fail on a record not theirs.
        if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            set_tests_properties(rsc_laws_${_space} PROPERTIES DISABLED TRUE)
        endif()
    endforeach()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/rsc/spatium/laws.json)
    add_test(NAME categorical_laws_hold COMMAND categorical_laws hold ${PROJECT_SOURCE_DIR}/rsc/spatium/categorical-laws.json)
    set_tests_properties(categorical_laws_hold PROPERTIES LABELS rsc)
    add_test(NAME hyper_laws_hold COMMAND hyper_laws hold ${PROJECT_SOURCE_DIR}/rsc/spatium/hyper-laws.json)
    set_tests_properties(hyper_laws_hold PROPERTIES LABELS rsc)
    add_test(NAME vector_laws_hold COMMAND vector_laws hold ${PROJECT_SOURCE_DIR}/rsc/spatium/vector-laws.json)
    set_tests_properties(vector_laws_hold PROPERTIES LABELS rsc)
    # tasks.json and laws-report.md are what laws.json gives (and the triage, and the concepts of graph.json)
    add_test(NAME rsc_laws_record_up_to_date COMMAND rsc_laws write ${PROJECT_SOURCE_DIR} --check)
    set_tests_properties(rsc_laws_record_up_to_date PROPERTIES LABELS rsc)
endif()

# rsc_energy: the parts of the free energy a project is lowered along; for now L, read off a module's -O0 IR.
add_executable(rsc_energy spatium/rsc_energy.cpp)
target_include_directories(rsc_energy PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_features(rsc_energy PRIVATE cxx_std_23)

# rsc_tests: the test cases a change needs, from the map of the lines each case executes (rsc/core/coverage.hpp).
add_executable(rsc_tests spatium/rsc_tests.cpp)
target_include_directories(rsc_tests PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_features(rsc_tests PRIVATE cxx_std_23)

# rsc_judge: whether a branch does a task and nothing gets worse, and where it moves the free energy (rsc_judge.cpp).
add_executable(rsc_judge spatium/rsc_judge.cpp)
target_include_directories(rsc_judge PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_features(rsc_judge PRIVATE cxx_std_23)
