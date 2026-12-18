#include <stddef.h>

typedef void (*init_fn)(void);

extern init_fn __csos_ctors_start[];
extern init_fn __csos_ctors_end[];
extern init_fn __csos_init_array_start[];
extern init_fn __csos_init_array_end[];

void __csos_run_ctors(void)
{
    init_fn *p;

    for (p = __csos_ctors_start; p < __csos_ctors_end; ++p)
    {
        if (*p != (init_fn)0 && (unsigned long)*p != (unsigned long)-1)
            (*p)();
    }

    for (p = __csos_init_array_start; p < __csos_init_array_end; ++p)
    {
        if (*p != (init_fn)0)
            (*p)();
    }
}
