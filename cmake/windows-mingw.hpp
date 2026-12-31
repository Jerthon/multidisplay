// Entra antes de todo arquivo C++ do Windows, inclusive os de terceiros (ver windows-mingw.cmake).
// A trava compartilhada da winpthreads recusa uma das threads quando duas a estreiam juntas, o que derruba
// o programa, e nunca devolve a memória que pega. Sem ela, a libstdc++ usa a própria.
#pragma once
#include <bits/c++config.h>
#undef _GLIBCXX_USE_PTHREAD_RWLOCK_T
