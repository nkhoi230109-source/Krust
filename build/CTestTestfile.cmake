# CMake generated Testfile for 
# Source directory: /var/home/nkhoi/Projects/Krust
# Build directory: /var/home/nkhoi/Projects/Krust/build
# 
# This file includes the relevant testing commands required for 
# testing this directory and lists subdirectories to be tested as well.
add_test([=[unit_tests]=] "/var/home/nkhoi/Projects/Krust/build/krust_unit_tests")
set_tests_properties([=[unit_tests]=] PROPERTIES  _BACKTRACE_TRIPLES "/var/home/nkhoi/Projects/Krust/CMakeLists.txt;126;add_test;/var/home/nkhoi/Projects/Krust/CMakeLists.txt;0;")
add_test([=[e2e_tests]=] "/usr/bin/python3.15" "/var/home/nkhoi/Projects/Krust/tests/e2e/run_e2e.py" "--krustc" "/var/home/nkhoi/Projects/Krust/build/krustc" "--root" "/var/home/nkhoi/Projects/Krust" "--suite" "e2e")
set_tests_properties([=[e2e_tests]=] PROPERTIES  _BACKTRACE_TRIPLES "/var/home/nkhoi/Projects/Krust/CMakeLists.txt;129;add_test;/var/home/nkhoi/Projects/Krust/CMakeLists.txt;0;")
add_test([=[diagnostic_tests]=] "/usr/bin/python3.15" "/var/home/nkhoi/Projects/Krust/tests/e2e/run_e2e.py" "--krustc" "/var/home/nkhoi/Projects/Krust/build/krustc" "--root" "/var/home/nkhoi/Projects/Krust" "--suite" "diagnostics")
set_tests_properties([=[diagnostic_tests]=] PROPERTIES  _BACKTRACE_TRIPLES "/var/home/nkhoi/Projects/Krust/CMakeLists.txt;136;add_test;/var/home/nkhoi/Projects/Krust/CMakeLists.txt;0;")
add_test([=[llvm_ir_tests]=] "/usr/bin/python3.15" "/var/home/nkhoi/Projects/Krust/tests/e2e/run_e2e.py" "--krustc" "/var/home/nkhoi/Projects/Krust/build/krustc" "--root" "/var/home/nkhoi/Projects/Krust" "--suite" "llvm_ir")
set_tests_properties([=[llvm_ir_tests]=] PROPERTIES  _BACKTRACE_TRIPLES "/var/home/nkhoi/Projects/Krust/CMakeLists.txt;143;add_test;/var/home/nkhoi/Projects/Krust/CMakeLists.txt;0;")
add_test([=[examples_smoke]=] "/usr/bin/python3.15" "/var/home/nkhoi/Projects/Krust/tests/e2e/run_e2e.py" "--krustc" "/var/home/nkhoi/Projects/Krust/build/krustc" "--root" "/var/home/nkhoi/Projects/Krust" "--suite" "examples")
set_tests_properties([=[examples_smoke]=] PROPERTIES  _BACKTRACE_TRIPLES "/var/home/nkhoi/Projects/Krust/CMakeLists.txt;150;add_test;/var/home/nkhoi/Projects/Krust/CMakeLists.txt;0;")
