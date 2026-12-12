#!/bin/bash
# bench build: bash bld.sh [srcdir]  -> <srcdir>/build/regamedll/cs.so ; make.rc has the result
S=${1:-$HOME/prac/rgd}
export LD_LIBRARY_PATH=$HOME/tc/root/usr/lib/x86_64-linux-gnu PATH=$HOME/tc/bin:$PATH
cd $S; mkdir -p build; cd build; rm -f make.rc
[ -f Makefile ] || CC=$HOME/tc/bin/gcc CXX=$HOME/tc/bin/g++ cmake -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM=$HOME/tc/bin/make .. > cmake.log 2>&1
nice -n 12 timeout 3000 make -j2 > make.log 2>&1; echo rc $? > make.rc
