/* Minimal C++ runtime support for CSOS. */
#include <__csos_cxx.hpp>

extern "C" {
void *memalign(size_t alignment, size_t size);
}

void *operator new(size_t n)
{
  if (n == 0)
    n = 1;
  void *p = ::malloc(n);
  if (!p)
    __builtin_abort();
  return p;
}

void *operator new[](size_t n)
{
  return ::operator new(n);
}

void operator delete(void *p) noexcept
{
  if (p)
    ::free(p);
}

void operator delete[](void *p) noexcept
{
  if (p)
    ::free(p);
}

void operator delete(void *p, size_t) noexcept
{
  if (p)
    ::free(p);
}

void operator delete[](void *p, size_t) noexcept
{
  if (p)
    ::free(p);
}

static void *aligned_alloc_impl(size_t n, size_t align)
{
  if (align < sizeof(void *))
    align = sizeof(void *);
  char *raw = static_cast<char *>(::malloc(n + align + sizeof(void *)));
  if (!raw)
    return nullptr;
  uintptr_t base = reinterpret_cast<uintptr_t>(raw) + sizeof(void *);
  uintptr_t aligned = (base + align - 1) & ~(align - 1);
  reinterpret_cast<void **>(aligned)[-1] = raw;
  return reinterpret_cast<void *>(aligned);
}

static void aligned_free_impl(void *p)
{
  if (!p)
    return;
  void *raw = reinterpret_cast<void **>(p)[-1];
  ::free(raw);
}

void *operator new(size_t n, const std::nothrow_t &) noexcept
{
  if (n == 0)
    n = 1;
  return ::malloc(n);
}

void *operator new[](size_t n, const std::nothrow_t &) noexcept
{
  if (n == 0)
    n = 1;
  return ::malloc(n);
}

void operator delete(void *p, const std::nothrow_t &) noexcept
{
  if (p)
    ::free(p);
}

void operator delete[](void *p, const std::nothrow_t &) noexcept
{
  if (p)
    ::free(p);
}

void *operator new(size_t n, std::align_val_t a)
{
  if (n == 0)
    n = 1;
  void *p = aligned_alloc_impl(n, static_cast<size_t>(a));
  if (!p)
    __builtin_abort();
  return p;
}

void *operator new[](size_t n, std::align_val_t a)
{
  return ::operator new(n, a);
}

void operator delete(void *p, std::align_val_t) noexcept
{
  aligned_free_impl(p);
}

void operator delete[](void *p, std::align_val_t) noexcept
{
  aligned_free_impl(p);
}

void operator delete(void *p, size_t, std::align_val_t) noexcept
{
  aligned_free_impl(p);
}

void operator delete[](void *p, size_t, std::align_val_t) noexcept
{
  aligned_free_impl(p);
}

namespace std {

const nothrow_t nothrow = {};

void terminate() noexcept
{
  __builtin_abort();
}

} /* namespace std */

/* ---- C++ ABI support used by freestanding code ---- */

namespace {
struct atexit_entry
{
  void (*func)(void *);
  void *arg;
  struct atexit_entry *next;
};
atexit_entry *atexit_head;
bool atexit_registered;

void run_cxx_atexit()
{
  while (atexit_head)
  {
    atexit_entry *e = atexit_head;
    atexit_head = e->next;
    if (e->func)
      e->func(e->arg);
    ::free(e);
  }
}
} /* namespace */

extern "C" int __cxa_atexit(void (*func)(void *), void *arg, void *dso)
{
  (void)dso;
  atexit_entry *e = static_cast<atexit_entry *>(::malloc(sizeof(atexit_entry)));
  if (!e)
    return -1;
  e->func = func;
  e->arg = arg;
  e->next = atexit_head;
  atexit_head = e;
  if (!atexit_registered)
  {
    atexit_registered = true;
    ::atexit(run_cxx_atexit);
  }
  return 0;
}

extern "C" void __cxa_finalize(void *dso)
{
  (void)dso;
  run_cxx_atexit();
}

extern "C" int __cxa_guard_acquire(unsigned long long *g)
{
  if (*g & 1ULL)
    return 0;
  return 1;
}

extern "C" void __cxa_guard_release(unsigned long long *g)
{
  *g |= 1ULL;
}

extern "C" void __cxa_guard_abort(unsigned long long *g)
{
  *g &= ~1ULL;
}

extern "C" void __cxa_pure_virtual()
{
  __builtin_abort();
}

extern "C" void __cxa_deleted_virtual()
{
  __builtin_abort();
}

extern "C" {
void *__dso_handle = &__dso_handle;
}

/* Some GCC-generated code references __cxa_throw even with -fno-exceptions
   only when exceptions are enabled; keep aborting stubs out of the way. */
