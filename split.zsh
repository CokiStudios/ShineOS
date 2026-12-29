#!/bin/zsh
# Parte una imagen en trozos de menos de 2 GB y escribe la lista NOMBRE.sha256.
# split.zsh IMAGEN CARPETA [MiB por parte]
set -eu
img=$1 out=$2 mb=${3:-1700}; name=${img:t}
mkdir -p $out; [[ -z $(ls $out) ]] || { print -u2 "La carpeta no está vacía"; exit 1 }
size=$(stat -f %z $img); n=$(( (size + mb * 1048576 - 1) / (mb * 1048576) ))
for i in {1..$n}; do dd if=$img of=$out/$name.${(l:3::0:)i} bs=1m skip=$(( (i - 1) * mb )) count=$mb 2>/dev/null & done; wait
cd $out; { cat $name.<->| shasum -a 256 | sed "s/-\$/$name/"; for i in {1..$n}; do shasum -a 256 $name.${(l:3::0:)i}; done } > $name.sha256
cat $name.sha256
