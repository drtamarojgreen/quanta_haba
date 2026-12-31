// bdd_main.cpp - entry point of the BDD suite: bdd_tests [options] [features...]
#include "bdd.h"

#ifndef HABA_BDD_FEATURES
#define HABA_BDD_FEATURES "tests/bdd/features"
#endif

int main(int argc, char** argv) { return bdd::runMain(argc, argv, HABA_BDD_FEATURES); }
