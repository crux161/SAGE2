// SPDX-License-Identifier: Apache-2.0
#include <cstdio>
#include <exception>
int run_window(int, char**);
int main(int argc,char** argv) {
    try {return run_window(argc,argv);}
    catch(const std::exception& error) {std::fprintf(stderr,"player: %s\n",error.what());return 1;}
}
