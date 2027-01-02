/* Give every thread started with the default stack the size in EDI_STACK_KB, to find what the program needs. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdlib.h>
#ifdef __APPLE__
#define REAL pthread_create
#else
#include <dlfcn.h>
#endif
typedef int (*create_t)(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
static int sized(create_t real, pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) {
    const char *kb = getenv("EDI_STACK_KB");
    size_t want = kb ? (size_t)atol(kb) * 1024 : 0, has = 0, standard = 0;
    pthread_attr_t own;
    pthread_attr_init(&own);
    pthread_attr_getstacksize(&own, &standard);
    if (a) pthread_attr_getstacksize(a, &has);
    if (!want || (a && has != standard)) { pthread_attr_destroy(&own); return real(t, a, f, x); }
    int r;
    if (a) { pthread_attr_t *m = (pthread_attr_t *)a; pthread_attr_setstacksize(m, want); r = real(t, m, f, x); pthread_attr_setstacksize(m, has); }
    else { pthread_attr_setstacksize(&own, want); r = real(t, &own, f, x); }
    pthread_attr_destroy(&own);
    return r;
}
#ifdef __APPLE__
static int mine(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { return sized(pthread_create, t, a, f, x); }
__attribute__((used, section("__DATA,__interpose"))) static struct { const void *n, *o; } swap = {(const void *)mine, (const void *)pthread_create};
#else
int pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) {
    static create_t real;
    if (!real) real = (create_t)dlsym(RTLD_NEXT, "pthread_create");
    return sized(real, t, a, f, x);
}
#endif
