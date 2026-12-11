# rsc_route: the routes to an operation on a type of the library, read off rsc/spatium/graph.json.
# Not part of ALL: build it by name (`ninja -C build rsc_route`). It includes rsc/core only; the
# library is not linked, because the graph is data.
add_executable(rsc_route EXCLUDE_FROM_ALL spatium/rsc_route.cpp)
target_include_directories(rsc_route PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_features(rsc_route PRIVATE cxx_std_23)
target_compile_definitions(rsc_route PRIVATE
    RSC_GRAPH_JSON="${PROJECT_SOURCE_DIR}/rsc/spatium/graph.json")

# categorical_laws: the laws of the distributions sized at run time (spaces/categorical.hpp), found and checked by
# rsc/core/law_engine.hpp in double, float and Interval; `categorical_laws 7 > rsc/spatium/categorical-laws.json`
# records them again after a change that is meant to move them.
add_executable(categorical_laws spatium/categorical_laws.cpp)
target_include_directories(categorical_laws PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(categorical_laws PRIVATE spatium_sdk)
target_compile_features(categorical_laws PRIVATE cxx_std_23)

# rsc_laws: the laws of the spaces of the connectivity matrix (rsc_laws.cpp), recorded in rsc/spatium/laws.json.
add_executable(rsc_laws spatium/rsc_laws.cpp)
target_include_directories(rsc_laws PRIVATE ${PROJECT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/tests/connectivity)
target_link_libraries(rsc_laws PRIVATE spatium_sdk)
target_compile_features(rsc_laws PRIVATE cxx_std_23)
# optimised in every build type: the derived spaces integrate their geodesics, slow unoptimised
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(rsc_laws PRIVATE -O2)
endif()

# The recorded laws hold where they held: a test a space of the matrix (`ctest -R rsc_laws_S2` checks one), and one
# for the distributions. A law that now fails is a regression; one that now holds is a gain, recorded by discovering again.
if(SPATIUM_BUILD_TESTS)
    file(READ ${PROJECT_SOURCE_DIR}/rsc/spatium/laws.json _laws)
    string(JSON _n LENGTH "${_laws}" spaces)
    math(EXPR _last "${_n} - 1")
    foreach(_i RANGE ${_last})
        string(JSON _space GET "${_laws}" spaces ${_i})
        add_test(NAME rsc_laws_${_space} COMMAND rsc_laws hold ${PROJECT_SOURCE_DIR}/rsc/spatium/laws.json ${_space})
        set_tests_properties(rsc_laws_${_space} PROPERTIES LABELS rsc)
    endforeach()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/rsc/spatium/laws.json)
    add_test(NAME categorical_laws_hold COMMAND categorical_laws hold ${PROJECT_SOURCE_DIR}/rsc/spatium/categorical-laws.json)
    set_tests_properties(categorical_laws_hold PROPERTIES LABELS rsc)
endif()
