cmake_minimum_required(VERSION 3.20)
project(Krust VERSION 1.0.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Locate LLVM (prefer /usr/lib64/llvm23 if present alongside default search)
if(NOT DEFINED LLVM_DIR AND EXISTS "/usr/lib64/llvm23/lib64/cmake/llvm/LLVMConfig.cmake")
    set(LLVM_DIR "/usr/lib64/llvm23/lib64/cmake/llvm")
endif()

find_package(LLVM REQUIRED CONFIG)
message(STATUS "Found LLVM ${LLVM_PACKAGE_VERSION} at ${LLVM_DIR}")

# Detect whether LLVM provides a monolithic shared library or individual static libs
set(KRUST_LLVM_LIBS "")
if(TARGET LLVM)
    set(KRUST_LLVM_LIBS LLVM)
else()
    llvm_map_components_to_libnames(KRUST_LLVM_LIBS
        Core Support Target TargetParser Passes Analysis TransformUtils
        ScalarOpts InstCombine Vectorize IPO BitWriter Object MC
        AllTargetsCodeGens AllTargetsAsmParsers AllTargetsDescs AllTargetsInfos
    )
endif()

add_library(krust_flags INTERFACE)
target_include_directories(krust_flags INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_include_directories(krust_flags SYSTEM INTERFACE
    ${LLVM_INCLUDE_DIRS}
)
separate_arguments(KRUST_LLVM_DEFS NATIVE_COMMAND "${LLVM_DEFINITIONS}")
target_compile_definitions(krust_flags INTERFACE ${KRUST_LLVM_DEFS})
target_compile_options(krust_flags INTERFACE
    -Wall -Wextra -Wpedantic -Wno-unused-parameter
)

# Check if LLVM was built with -fno-rtti; match if needed (we avoid dynamic_cast/typeid anyway)
if(NOT LLVM_ENABLE_RTTI)
    target_compile_options(krust_flags INTERFACE -fno-rtti)
endif()

# ---------------------------------------------------------------------------
# Layered static libraries (Clang-style strict DAG dependencies)
# ---------------------------------------------------------------------------

add_library(krustBasic STATIC
    lib/Basic/SourceManager.cpp
    lib/Basic/Diagnostic.cpp
    lib/Basic/TargetInfo.cpp
)
target_link_libraries(krustBasic PUBLIC krust_flags ${KRUST_LLVM_LIBS})

add_library(krustLex STATIC
    lib/Lex/Lexer.cpp
)
target_link_libraries(krustLex PUBLIC krustBasic)

add_library(krustAST STATIC
    lib/AST/Type.cpp
    lib/AST/ASTPrinter.cpp
)
target_link_libraries(krustAST PUBLIC krustBasic)

add_library(krustParse STATIC
    lib/Parse/Parser.cpp
)
target_link_libraries(krustParse PUBLIC krustLex krustAST)

add_library(krustSema STATIC
    lib/Sema/Scope.cpp
    lib/Sema/Layout.cpp
    lib/Sema/ConstEval.cpp
    lib/Sema/TypeUnifier.cpp
    lib/Sema/Monomorphizer.cpp
    lib/Sema/Sema.cpp
)
target_link_libraries(krustSema PUBLIC krustAST krustParse)

add_library(krustCodeGen STATIC
    lib/CodeGen/TargetABI.cpp
    lib/CodeGen/CGModule.cpp
    lib/CodeGen/CodeGen.cpp
)
target_link_libraries(krustCodeGen PUBLIC krustSema ${KRUST_LLVM_LIBS})

add_library(krustFrontend STATIC
    lib/Frontend/CompilerInstance.cpp
)
target_link_libraries(krustFrontend PUBLIC krustCodeGen)

add_library(krustDriver STATIC
    lib/Driver/Options.cpp
    lib/Driver/Driver.cpp
)
target_link_libraries(krustDriver PUBLIC krustFrontend)

# ---------------------------------------------------------------------------
# Compiler executable
# ---------------------------------------------------------------------------

add_executable(krustc tools/krustc/main.cpp)
target_link_libraries(krustc PRIVATE krustDriver)

# ---------------------------------------------------------------------------
# Testing
# ---------------------------------------------------------------------------

enable_testing()

option(KRUST_BUILD_TESTS "Build Krust unit and integration tests" ON)
if(KRUST_BUILD_TESTS)
    add_executable(krust_unit_tests
        tests/unit/test_main.cpp
        tests/unit/test_lexer.cpp
        tests/unit/test_parser.cpp
        tests/unit/test_sema_layout.cpp
        tests/unit/test_unifier_consteval.cpp
        tests/unit/test_abi_codegen.cpp
    )
    target_link_libraries(krust_unit_tests PRIVATE krustFrontend krustDriver)
    add_test(NAME unit_tests COMMAND krust_unit_tests)

    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(
        NAME e2e_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_e2e.py
                --krustc $<TARGET_FILE:krustc>
                --root ${CMAKE_CURRENT_SOURCE_DIR}
                --suite e2e
    )
    add_test(
        NAME diagnostic_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_e2e.py
                --krustc $<TARGET_FILE:krustc>
                --root ${CMAKE_CURRENT_SOURCE_DIR}
                --suite diagnostics
    )
    add_test(
        NAME llvm_ir_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_e2e.py
                --krustc $<TARGET_FILE:krustc>
                --root ${CMAKE_CURRENT_SOURCE_DIR}
                --suite llvm_ir
    )
    add_test(
        NAME examples_smoke
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_e2e.py
                --krustc $<TARGET_FILE:krustc>
                --root ${CMAKE_CURRENT_SOURCE_DIR}
                --suite examples
    )
endif()
