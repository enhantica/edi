/* HDF5 looks for filter plugins with dlopen. edi builds it without plugin support, so these stand in for the
   system's dl functions (renamed in EdiHdf5.cmake) and always fail: libedi_core.a then links without libdl. */
#include <dlfcn.h>
#include <stddef.h>

void *dlopen(const char *file, int mode) {
    (void)file;
    (void)mode;
    return NULL;
}

void *dlsym(void *handle, const char *name) {
    (void)handle;
    (void)name;
    return NULL;
}

int dlclose(void *handle) {
    (void)handle;
    return 0;
}

char *dlerror(void) {
    static char message[] = "edi reads HDF5 without plugins";
    return message;
}
