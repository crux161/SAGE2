// SPDX-License-Identifier: Apache-2.0
#include <cstdio>
#include <exception>
#include <string>
int run_window(int, char**);
int run_world_tour(int, char**);
int run_fx_self_test(int, char**);
int main(int argc,char** argv) {
    try {
        const std::string mode = argc > 1 ? argv[1] : "";
        if (mode == "--world" || mode == "--world-shots" || mode == "--m8-self-test" || mode == "--m9-self-test") return run_world_tour(argc, argv);
        if (mode == "--fx-self-test") return run_fx_self_test(argc, argv);
        return run_window(argc,argv);}
    catch(const std::exception& error) {std::fprintf(stderr,"player: %s\n",error.what());return 1;}
}
