#!/bin/zsh
# Tests of the engine with a small set of parts
set -eu
cd ${0:h}/..; S=$(mktemp -d); trap 'rm -rf $S' EXIT
head -c 13001001 /dev/urandom > $S/Test-1.0.iso; zsh split.zsh $S/Test-1.0.iso "$S/parts á" 4 > /dev/null
c++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined engine/unite.cpp tests/test.cpp -o $S/t
$S/t "$S/parts á" $S/Test-1.0.iso
