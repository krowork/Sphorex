// Sphorex — loops that take several cells at once (not part of the public
// headers).
//
// The same operations in the same order on every cell, so the results are the
// same bit for bit whatever the processor: neither macro lets the compiler
// merge or reorder them. Other compilers just run the plain loop. In GCC they
// need -fno-trapping-math where the loop makes choices (see CMakeLists.txt).
#pragma once

/// Before a function: compiled for wider vectors (AVX2) too, and the best
/// version for the processor is chosen as the program starts. Not with FMA,
/// which would round differently.
#if defined(__GNUC__) && !defined(__clang__) && defined(__x86_64__) && defined(__gnu_linux__) && \
    !defined(__SANITIZE_THREAD__) && !defined(__SANITIZE_ADDRESS__)
#define SPHOREX_WIDE __attribute__((target_clones("avx2", "default")))
#else
#define SPHOREX_WIDE
#endif

/// Before a function that a SPHOREX_WIDE one calls: inlined into each of
/// its versions, so that it is compiled for wider vectors too (a function of
/// its own would be compiled for the default ones only).
#if defined(__GNUC__) || defined(__clang__)
#define SPHOREX_INLINE __attribute__((always_inline)) inline
#elif defined(_MSC_VER)
#define SPHOREX_INLINE __forceinline
#else
#define SPHOREX_INLINE inline
#endif

/// Before a loop: no iteration reads what another one writes (the compiler
/// cannot tell when there are many arrays).
#if defined(__clang__)
#define SPHOREX_EACH_APART _Pragma("clang loop vectorize(assume_safety)")
#elif defined(__GNUC__)
#define SPHOREX_EACH_APART _Pragma("GCC ivdep")
#else
#define SPHOREX_EACH_APART
#endif
