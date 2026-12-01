#!/bin/sh
# Compila e executa os testes do núcleo (precisa de g++ e zlib). Funciona no Termux e no PC.
set -e
cd "$(dirname "$0")"
${CXX:-g++} -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Iinclude -Isrc \
  src/client.cpp src/des.cpp tests/test_main.cpp -lz -lpthread -o /tmp/tvnc_core_tests
/tmp/tvnc_core_tests
