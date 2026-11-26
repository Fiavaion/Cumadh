// LEMON's configuration, written by hand for Cumadh instead of generated from config.h.in by
// LEMON's own CMake: QuadriFlow uses only LEMON's graphs and flow algorithms, which are
// header-only (LEMON_ONLY_TEMPLATES, set by src/remesh/CMakeLists.txt), so there is no LP
// or MIP solver and no thread support to configure.
#define LEMON_VERSION "1.3.1"
#define LEMON_HAVE_LONG_LONG 1

#define _LEMON_CPLEX 1
#define _LEMON_CLP 2
#define _LEMON_GLPK 3
#define _LEMON_SOPLEX 4
#define _LEMON_CBC 5
