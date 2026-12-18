/* Minimal C++ standard library support for CSOS.
 *
 * This is intentionally a small, self-contained implementation aimed at
 * building GCC/binutils and ordinary freestanding CSOS C++ programs.  It is
 * not ABI compatible with GNU libstdc++.
 */
#ifndef __CSOS_CXX_HPP
#define __CSOS_CXX_HPP

extern "C" {
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <limits.h>
#include <float.h>
#include <errno.h>
#include <ctype.h>
#include <time.h>
}

/* ---- Global allocation functions (defined in libstdc++.a) ---- */
void *operator new(size_t);
void *operator new[](size_t);
void operator delete(void *) noexcept;
void operator delete[](void *) noexcept;
void operator delete(void *, size_t) noexcept;
void operator delete[](void *, size_t) noexcept;

inline void *operator new(size_t, void *p) noexcept { return p; }
inline void *operator new[](size_t, void *p) noexcept { return p; }
inline void operator delete(void *, void *) noexcept {}
inline void operator delete[](void *, void *) noexcept {}

namespace std {
enum class align_val_t : size_t {};
struct nothrow_t {};
}

void *operator new(size_t, const std::nothrow_t &) noexcept;
void *operator new[](size_t, const std::nothrow_t &) noexcept;
void operator delete(void *, const std::nothrow_t &) noexcept;
void operator delete[](void *, const std::nothrow_t &) noexcept;
void *operator new(size_t, std::align_val_t);
void *operator new[](size_t, std::align_val_t);
void operator delete(void *, std::align_val_t) noexcept;
void operator delete[](void *, std::align_val_t) noexcept;
void operator delete(void *, size_t, std::align_val_t) noexcept;
void operator delete[](void *, size_t, std::align_val_t) noexcept;

namespace std {

class istream;
class ostream;

typedef decltype(nullptr) nullptr_t;
using ::size_t;
using ::ptrdiff_t;
using ::max_align_t;
using ::int8_t;
using ::uint8_t;
using ::int16_t;
using ::uint16_t;
using ::int32_t;
using ::uint32_t;
using ::int64_t;
using ::uint64_t;
using ::intptr_t;
using ::uintptr_t;
using ::intmax_t;
using ::uintmax_t;
using ::int_fast8_t;
using ::int_fast16_t;
using ::int_fast32_t;
using ::int_fast64_t;
using ::uint_fast8_t;
using ::uint_fast16_t;
using ::uint_fast32_t;
using ::uint_fast64_t;
using ::int_least8_t;
using ::int_least16_t;
using ::int_least32_t;
using ::int_least64_t;
using ::uint_least8_t;
using ::uint_least16_t;
using ::uint_least32_t;
using ::uint_least64_t;
using ::div_t;
using ::ldiv_t;
using ::lldiv_t;
using ::time_t;
using ::clock_t;
using ::FILE;
using ::stdin;
using ::stdout;
using ::stderr;

using ::malloc;
using ::calloc;
using ::realloc;
using ::free;
using ::getenv;
using ::setenv;
using ::unsetenv;
using ::putenv;
using ::exit;
using ::_Exit;
using ::abort;
using ::atexit;
using ::system;
using ::atoi;
using ::atol;
using ::atoll;
using ::atof;
using ::strtod;
using ::strtof;
using ::strtold;
using ::strtol;
using ::strtoul;
using ::strtoll;
using ::strtoull;
using ::realpath;
using ::mktemp;
using ::qsort;
using ::bsearch;
using ::rand;
using ::srand;
using ::div;
using ::ldiv;
using ::lldiv;

using ::strlen;
using ::strcpy;
using ::strncpy;
using ::strcat;
using ::strncat;
using ::strcmp;
using ::strncmp;
using ::strchr;
using ::strrchr;
using ::strstr;
using ::strnlen;
using ::strspn;
using ::strcspn;
using ::strpbrk;
using ::strtok;
using ::strtok_r;
using ::strdup;
using ::strndup;
using ::strerror;
using ::strcasecmp;
using ::strncasecmp;
using ::strcoll;
using ::strxfrm;
using ::memcpy;
using ::memmove;
using ::memset;
using ::memcmp;
using ::memchr;

using ::fopen;
using ::freopen;
using ::fdopen;
using ::tmpfile;
using ::fclose;
using ::fflush;
using ::fread;
using ::fwrite;
using ::fgetc;
using ::getc;
using ::getchar;
using ::ungetc;
using ::fgets;
using ::fputc;
using ::putc;
using ::putchar;
using ::fputs;
using ::puts;
using ::fprintf;
using ::vfprintf;
using ::printf;
using ::vprintf;
using ::sprintf;
using ::vsprintf;
using ::snprintf;
using ::vsnprintf;
using ::fscanf;
using ::scanf;
using ::sscanf;
using ::vfscanf;
using ::vsscanf;
using ::fseek;
using ::ftell;
using ::rewind;
using ::fgetpos;
using ::fsetpos;
using ::feof;
using ::ferror;
using ::clearerr;
using ::fileno;
using ::setbuf;
using ::setvbuf;
using ::perror;
using ::remove;
using ::rename;

using ::isascii;
using ::isalnum;
using ::isalpha;
using ::isblank;
using ::iscntrl;
using ::isdigit;
using ::isgraph;
using ::islower;
using ::isprint;
using ::ispunct;
using ::isspace;
using ::isupper;
using ::isxdigit;
using ::toascii;
using ::tolower;
using ::toupper;

using ::errno;
using ::time;
using ::clock;
using ::difftime;
using ::mktime;
using ::gmtime;
using ::localtime;
using ::gmtime_r;
using ::localtime_r;
using ::asctime;
using ::ctime;
using ::strftime;
using ::clock_gettime;
using ::clock_getres;
using ::nanosleep;

extern const nothrow_t nothrow;

struct exception
{
  virtual ~exception() {}
  virtual const char *what() const noexcept { return "exception"; }
};

struct bad_alloc : public exception
{
  const char *what() const noexcept override { return "bad_alloc"; }
};

struct bad_cast : public exception
{
  const char *what() const noexcept override { return "bad_cast"; }
};

struct bad_typeid : public exception
{
  const char *what() const noexcept override { return "bad_typeid"; }
};

void terminate() noexcept;

/* ---- type_traits ---- */
struct true_type
{
  static const bool value = true;
  typedef true_type type;
  typedef bool value_type;
};
struct false_type
{
  static const bool value = false;
  typedef false_type type;
  typedef bool value_type;
};

template <class T, T v>
struct integral_constant
{
  static const T value = v;
  typedef T value_type;
  typedef integral_constant<T, v> type;
  operator T() const noexcept { return value; }
  T operator()() const noexcept { return value; }
};

template <bool B>
using bool_constant = integral_constant<bool, B>;

template <bool B, class T = void>
struct enable_if {};
template <class T>
struct enable_if<true, T>
{
  typedef T type;
};
template <bool B, class T = void>
using enable_if_t = typename enable_if<B, T>::type;

template <bool B, class T, class F>
struct conditional
{
  typedef T type;
};
template <class T, class F>
struct conditional<false, T, F>
{
  typedef F type;
};
template <bool B, class T, class F>
using conditional_t = typename conditional<B, T, F>::type;

template <class T>
struct remove_const { typedef T type; };
template <class T>
struct remove_const<const T> { typedef T type; };
template <class T>
struct remove_volatile { typedef T type; };
template <class T>
struct remove_volatile<volatile T> { typedef T type; };
template <class T>
struct remove_cv { typedef T type; };
template <class T>
struct remove_cv<const T> { typedef T type; };
template <class T>
struct remove_cv<volatile T> { typedef T type; };
template <class T>
struct remove_cv<const volatile T> { typedef T type; };
template <class T>
using remove_cv_t = typename remove_cv<T>::type;

template <class T>
struct remove_reference { typedef T type; };
template <class T>
struct remove_reference<T &> { typedef T type; };
template <class T>
struct remove_reference<T &&> { typedef T type; };
template <class T>
using remove_reference_t = typename remove_reference<T>::type;

template <class T>
struct remove_cvref { typedef remove_cv_t<remove_reference_t<T>> type; };
template <class T>
using remove_cvref_t = typename remove_cvref<T>::type;

template <class T>
struct is_lvalue_reference : false_type {};
template <class T>
struct is_lvalue_reference<T &> : true_type {};
template <class T>
struct is_rvalue_reference : false_type {};
template <class T>
struct is_rvalue_reference<T &&> : true_type {};
template <class T>
struct is_reference : integral_constant<bool, is_lvalue_reference<T>::value || is_rvalue_reference<T>::value> {};
template <class T>
struct is_const : false_type {};
template <class T>
struct is_const<const T> : true_type {};
template <class T>
struct is_volatile : false_type {};
template <class T>
struct is_volatile<volatile T> : true_type {};

template <class T, class U>
struct is_same : false_type {};
template <class T>
struct is_same<T, T> : true_type {};
template <class T, class U>
inline constexpr bool is_same_v = is_same<T, U>::value;

template <class T>
struct is_void : is_same<remove_cv_t<T>, void> {};
template <class T>
struct is_array : false_type {};
template <class T>
struct is_array<T[]> : true_type {};
template <class T, size_t N>
struct is_array<T[N]> : true_type {};
template <class T>
struct is_pointer : false_type {};
template <class T>
struct is_pointer<T *> : true_type {};
template <class T>
struct is_pointer<T * const> : true_type {};
template <class T>
struct is_function : false_type {};
template <class R, class... A>
struct is_function<R(A...)> : true_type {};

template <class T>
struct is_integral : false_type {};
template <> struct is_integral<bool> : true_type {};
template <> struct is_integral<char> : true_type {};
template <> struct is_integral<signed char> : true_type {};
template <> struct is_integral<unsigned char> : true_type {};
template <> struct is_integral<wchar_t> : true_type {};
template <> struct is_integral<char16_t> : true_type {};
template <> struct is_integral<char32_t> : true_type {};
template <> struct is_integral<short> : true_type {};
template <> struct is_integral<unsigned short> : true_type {};
template <> struct is_integral<int> : true_type {};
template <> struct is_integral<unsigned int> : true_type {};
template <> struct is_integral<long> : true_type {};
template <> struct is_integral<unsigned long> : true_type {};
template <> struct is_integral<long long> : true_type {};
template <> struct is_integral<unsigned long long> : true_type {};
template <class T>
struct is_integral<const T> : is_integral<T> {};
template <class T>
struct is_integral<volatile T> : is_integral<T> {};
template <class T>
struct is_integral<const volatile T> : is_integral<T> {};

template <class T>
struct is_floating_point : false_type {};
template <> struct is_floating_point<float> : true_type {};
template <> struct is_floating_point<double> : true_type {};
template <> struct is_floating_point<long double> : true_type {};
template <class T>
struct is_floating_point<const T> : is_floating_point<T> {};
template <class T>
struct is_floating_point<volatile T> : is_floating_point<T> {};

template <class T>
struct is_arithmetic : integral_constant<bool, is_integral<T>::value || is_floating_point<T>::value> {};
template <class T>
struct is_fundamental : integral_constant<bool, is_arithmetic<T>::value || is_void<T>::value> {};

template <class T>
struct is_unsigned : false_type {};
template <> struct is_unsigned<bool> : true_type {};
template <> struct is_unsigned<unsigned char> : true_type {};
template <> struct is_unsigned<unsigned short> : true_type {};
template <> struct is_unsigned<unsigned int> : true_type {};
template <> struct is_unsigned<unsigned long> : true_type {};
template <> struct is_unsigned<unsigned long long> : true_type {};

template <class T>
struct is_signed : integral_constant<bool, is_arithmetic<T>::value && !is_unsigned<T>::value && !is_same<T, bool>::value> {};

template <class T>
struct is_enum : integral_constant<bool, __is_enum(T)> {};
template <class T>
struct is_class : integral_constant<bool, __is_class(T)> {};
template <class T>
struct is_union : integral_constant<bool, __is_union(T)> {};
template <class T>
struct is_pod : integral_constant<bool, __is_pod(T)> {};
template <class T>
struct is_standard_layout : integral_constant<bool, __is_standard_layout(T)> {};
template <class T>
struct is_trivially_copyable : integral_constant<bool, __is_trivially_copyable(T)> {};
template <class T>
struct is_trivial : integral_constant<bool, __is_trivial(T)> {};
template <class T>
struct is_trivially_destructible : integral_constant<bool, __has_trivial_destructor(T)> {};
template <class T>
struct is_trivially_copyable_impl {};
template <class T>
struct is_destructible : integral_constant<bool, true> {};
template <class T>
struct is_nothrow_destructible : integral_constant<bool, __has_trivial_destructor(T) || true> {};
template <class T>
struct is_trivially_default_constructible : integral_constant<bool, __has_trivial_constructor(T)> {};
template <class T>
struct is_trivially_copy_constructible : integral_constant<bool, __has_trivial_copy(T)> {};
template <class T>
struct is_trivially_move_constructible : integral_constant<bool, __has_trivial_copy(T)> {};
template <class T>
struct is_trivially_copy_assignable : integral_constant<bool, __has_trivial_assign(T)> {};
template <class T>
struct is_trivially_move_assignable : integral_constant<bool, __has_trivial_assign(T)> {};
template <class T>
struct is_nothrow_default_constructible : integral_constant<bool, __is_nothrow_constructible(T)> {};
template <class T>
struct is_nothrow_copy_constructible : integral_constant<bool, __is_nothrow_constructible(T, const T &)> {};
template <class T>
struct is_nothrow_move_constructible : integral_constant<bool, __is_nothrow_constructible(T, T &&)> {};
template <class T, class U>
struct is_nothrow_copy_assignable : integral_constant<bool, __is_nothrow_assignable(T, const U &)> {};
template <class T, class U>
struct is_nothrow_move_assignable : integral_constant<bool, __is_nothrow_assignable(T, U &&)> {};
template <class Base, class Derived>
struct is_base_of : integral_constant<bool, __is_base_of(Base, Derived)> {};
template <class T, class U>
struct is_assignable : integral_constant<bool, __is_assignable(T, U)> {};
template <class T, class... Args>
struct is_constructible : integral_constant<bool, __is_constructible(T, Args...)> {};
template <class T, class... Args>
struct is_nothrow_constructible : integral_constant<bool, __is_nothrow_constructible(T, Args...)> {};
template <class T, class U>
struct is_nothrow_assignable : integral_constant<bool, __is_nothrow_assignable(T, U)> {};
template <class T>
struct is_default_constructible : integral_constant<bool, __is_constructible(T)> {};
template <class T>
struct is_copy_constructible : integral_constant<bool, __is_constructible(T, const T &)> {};
template <class T>
struct is_move_constructible : integral_constant<bool, __is_constructible(T, T &&)> {};
template <class T>
struct is_polymorphic : integral_constant<bool, __is_polymorphic(T)> {};
template <class T>
struct is_abstract : integral_constant<bool, __is_abstract(T)> {};
template <class T>
struct is_empty : integral_constant<bool, __is_empty(T)> {};
template <class T>
struct has_virtual_destructor : integral_constant<bool, __has_virtual_destructor(T)> {};

template <class T>
struct remove_extent { typedef T type; };
template <class T>
struct remove_extent<T[]> { typedef T type; };
template <class T, size_t N>
struct remove_extent<T[N]> { typedef T type; };
template <class T>
struct remove_all_extents { typedef T type; };
template <class T>
struct remove_all_extents<T[]> { typedef typename remove_all_extents<T>::type type; };
template <class T, size_t N>
struct remove_all_extents<T[N]> { typedef typename remove_all_extents<T>::type type; };

template <class T>
struct remove_pointer { typedef T type; };
template <class T>
struct remove_pointer<T *> { typedef T type; };
template <class T>
struct remove_pointer<T * const> { typedef T type; };
template <class T>
using remove_pointer_t = typename remove_pointer<T>::type;

template <class T>
struct add_lvalue_reference { typedef T &type; };
template <>
struct add_lvalue_reference<void> { typedef void type; };
template <>
struct add_lvalue_reference<const void> { typedef const void type; };
template <>
struct add_lvalue_reference<volatile void> { typedef volatile void type; };
template <>
struct add_lvalue_reference<const volatile void> { typedef const volatile void type; };

template <class T>
struct add_rvalue_reference { typedef T &&type; };
template <>
struct add_rvalue_reference<void> { typedef void type; };
template <>
struct add_rvalue_reference<const void> { typedef const void type; };
template <>
struct add_rvalue_reference<volatile void> { typedef volatile void type; };
template <>
struct add_rvalue_reference<const volatile void> { typedef const volatile void type; };

template <class T>
struct add_pointer { typedef typename remove_reference<T>::type *type; };
template <>
struct add_pointer<void> { typedef void *type; };

template <class T>
typename add_rvalue_reference<T>::type declval() noexcept;

template <class From, class To>
struct is_convertible
{
private:
  static void test(To);
  template <class F, class = decltype(test(declval<F>()))>
  static true_type check(int);
  template <class>
  static false_type check(...);

public:
  static const bool value = decltype(check<From>(0))::value;
};

template <class T>
struct decay
{
private:
  typedef remove_reference_t<T> U;
  typedef typename conditional<is_array<U>::value,
      typename remove_extent<U>::type *,
      typename conditional<is_function<U>::value, U *, U>::type>::type V;

public:
  typedef remove_cv_t<V> type;
};
template <class T>
using decay_t = typename decay<T>::type;

template <class T>
struct underlying_type
{
  typedef __underlying_type(T) type;
};
template <class T>
using underlying_type_t = typename underlying_type<T>::type;

template <class T>
struct make_unsigned { typedef T type; };
template <> struct make_unsigned<char> { typedef unsigned char type; };
template <> struct make_unsigned<signed char> { typedef unsigned char type; };
template <> struct make_unsigned<unsigned char> { typedef unsigned char type; };
template <> struct make_unsigned<short> { typedef unsigned short type; };
template <> struct make_unsigned<unsigned short> { typedef unsigned short type; };
template <> struct make_unsigned<int> { typedef unsigned int type; };
template <> struct make_unsigned<unsigned int> { typedef unsigned int type; };
template <> struct make_unsigned<long> { typedef unsigned long type; };
template <> struct make_unsigned<unsigned long> { typedef unsigned long type; };
template <> struct make_unsigned<long long> { typedef unsigned long long type; };
template <> struct make_unsigned<unsigned long long> { typedef unsigned long long type; };
template <> struct make_unsigned<wchar_t> { typedef unsigned int type; };
template <class T>
struct make_unsigned<const T> { typedef const typename make_unsigned<T>::type type; };
template <class T>
struct make_unsigned<volatile T> { typedef volatile typename make_unsigned<T>::type type; };

template <class...>
struct conjunction : true_type {};
template <class B>
struct conjunction<B> : B {};
template <class B, class... Bs>
struct conjunction<B, Bs...> : conditional<B::value, conjunction<Bs...>, B>::type {};

template <class...>
struct disjunction : false_type {};
template <class B>
struct disjunction<B> : B {};
template <class B, class... Bs>
struct disjunction<B, Bs...> : conditional<B::value, B, disjunction<Bs...>>::type {};

template <class B>
struct negation : integral_constant<bool, !B::value> {};

template <class T>
struct is_signed_impl : is_signed<T> {};

/* ---- utility / pair ---- */
template <class T>
constexpr typename remove_reference<T>::type &&move(T &&t) noexcept
{
  return static_cast<typename remove_reference<T>::type &&>(t);
}

template <class T>
constexpr T &&forward(typename remove_reference<T>::type &t) noexcept
{
  return static_cast<T &&>(t);
}

template <class T>
constexpr T &&forward(typename remove_reference<T>::type &&t) noexcept
{
  static_assert(!is_lvalue_reference<T>::value, "bad forward");
  return static_cast<T &&>(t);
}

template <class T>
void swap(T &a, T &b)
{
  T tmp(move(a));
  a = move(b);
  b = move(tmp);
}

template <class T, size_t N>
void swap(T (&a)[N], T (&b)[N])
{
  for (size_t i = 0; i < N; ++i)
    swap(a[i], b[i]);
}

template <class T>
const T &as_const(T &t) noexcept { return t; }

template <class T, class U = T>
T exchange(T &obj, U &&new_value)
{
  T old_value = move(obj);
  obj = forward<U>(new_value);
  return old_value;
}

template <class T1, class T2>
struct pair
{
  typedef T1 first_type;
  typedef T2 second_type;

  T1 first;
  T2 second;

  constexpr pair() : first(), second() {}
  constexpr pair(const T1 &a, const T2 &b) : first(a), second(b) {}
  template <class U1, class U2>
  constexpr pair(U1 &&a, U2 &&b)
      : first(std::forward<U1>(a)), second(std::forward<U2>(b)) {}
  template <class U1, class U2>
  constexpr pair(const pair<U1, U2> &p) : first(p.first), second(p.second) {}
  template <class U1, class U2>
  constexpr pair(pair<U1, U2> &&p)
      : first(std::forward<U1>(p.first)), second(std::forward<U2>(p.second)) {}

  pair(const pair &) = default;
  pair(pair &&) = default;

  pair &operator=(const pair &p)
  {
    first = p.first;
    second = p.second;
    return *this;
  }
  pair &operator=(pair &&p)
  {
    first = std::move(p.first);
    second = std::move(p.second);
    return *this;
  }

  void swap(pair &p)
  {
    std::swap(first, p.first);
    std::swap(second, p.second);
  }
};

template <class T1, class T2>
constexpr bool operator==(const pair<T1, T2> &a, const pair<T1, T2> &b)
{
  return a.first == b.first && a.second == b.second;
}
template <class T1, class T2>
constexpr bool operator!=(const pair<T1, T2> &a, const pair<T1, T2> &b)
{
  return !(a == b);
}
template <class T1, class T2>
constexpr bool operator<(const pair<T1, T2> &a, const pair<T1, T2> &b)
{
  return a.first < b.first || (!(b.first < a.first) && a.second < b.second);
}
template <class T1, class T2>
constexpr bool operator>(const pair<T1, T2> &a, const pair<T1, T2> &b)
{
  return b < a;
}
template <class T1, class T2>
constexpr bool operator<=(const pair<T1, T2> &a, const pair<T1, T2> &b)
{
  return !(b < a);
}
template <class T1, class T2>
constexpr bool operator>=(const pair<T1, T2> &a, const pair<T1, T2> &b)
{
  return !(a < b);
}

template <class T1, class T2>
pair<decay_t<T1>, decay_t<T2>> make_pair(T1 &&a, T2 &&b)
{
  return pair<decay_t<T1>, decay_t<T2>>(std::forward<T1>(a),
                                         std::forward<T2>(b));
}

/* ---- tuple ---- */
template <size_t I, class T>
struct tuple_leaf
{
  T value;
  tuple_leaf() : value() {}
  template <class U>
  explicit tuple_leaf(U &&u) : value(std::forward<U>(u)) {}
};

template <size_t I, class... Ts>
struct tuple_impl;

template <size_t I>
struct tuple_impl<I>
{
  tuple_impl() {}
};

template <size_t I, class T, class... Rest>
struct tuple_impl<I, T, Rest...> : tuple_leaf<I, T>, tuple_impl<I + 1, Rest...>
{
  tuple_impl() {}
  template <class U, class... Args>
  tuple_impl(U &&u, Args &&...args)
      : tuple_leaf<I, T>(std::forward<U>(u)),
        tuple_impl<I + 1, Rest...>(std::forward<Args>(args)...) {}
};

template <size_t I, class... Ts>
struct _nth_type;
template <class T, class... Rest>
struct _nth_type<0, T, Rest...> { typedef T type; };
template <size_t I, class T, class... Rest>
struct _nth_type<I, T, Rest...> : _nth_type<I - 1, Rest...> {};

template <class... Ts>
class tuple;

template <size_t I, class... Ts>
struct tuple_element
{
  typedef typename _nth_type<I, Ts...>::type type;
};
template <size_t I, class... Ts>
struct tuple_element<I, tuple<Ts...>>
{
  typedef typename _nth_type<I, Ts...>::type type;
};

template <class... Ts>
class tuple : public tuple_impl<0, Ts...>
{
  typedef tuple_impl<0, Ts...> base_type;

public:
  tuple() : base_type() {}
  tuple(const tuple &) = default;
  tuple(tuple &&) = default;
  tuple &operator=(const tuple &) = default;
  tuple &operator=(tuple &&) = default;
  template <class... Us,
            typename enable_if<sizeof...(Us) == sizeof...(Ts), int>::type = 0>
  explicit tuple(Us &&...args)
      : base_type(std::forward<Us>(args)...) {}
};

template <size_t I, class... Ts>
typename tuple_element<I, tuple<Ts...>>::type &
get(tuple<Ts...> &t)
{
  typedef typename tuple_element<I, tuple<Ts...>>::type elem;
  return static_cast<tuple_leaf<I, elem> &>(t).value;
}
template <size_t I, class... Ts>
const typename tuple_element<I, tuple<Ts...>>::type &
get(const tuple<Ts...> &t)
{
  typedef typename tuple_element<I, tuple<Ts...>>::type elem;
  return static_cast<const tuple_leaf<I, elem> &>(t).value;
}
template <size_t I, class... Ts>
typename tuple_element<I, tuple<Ts...>>::type &&
get(tuple<Ts...> &&t)
{
  typedef typename tuple_element<I, tuple<Ts...>>::type elem;
  return static_cast<elem &&>(static_cast<tuple_leaf<I, elem> &>(t).value);
}

/* ---- initializer_list ---- */
template <class E>
class initializer_list
{
  const E *begin_;
  size_t size_;
  constexpr initializer_list(const E *b, size_t n) noexcept
      : begin_(b), size_(n) {}

public:
  typedef E value_type;
  typedef const E *iterator;
  typedef const E *const_iterator;
  typedef size_t size_type;

  constexpr initializer_list() noexcept : begin_(nullptr), size_(0) {}
  constexpr size_t size() const noexcept { return size_; }
  constexpr const E *begin() const noexcept { return begin_; }
  constexpr const E *end() const noexcept { return begin_ + size_; }
};

template <class E>
constexpr const E *begin(initializer_list<E> il) noexcept { return il.begin(); }
template <class E>
constexpr const E *end(initializer_list<E> il) noexcept { return il.end(); }

/* ---- iterator helpers ---- */
template <class It>
struct reverse_iterator
{
  typedef typename It::difference_type difference_type;
  typedef typename It::value_type value_type;
  typedef typename It::pointer pointer;
  typedef typename It::reference reference;
  It current;

  reverse_iterator() : current() {}
  explicit reverse_iterator(It it) : current(it) {}
  It base() const { return current; }
  reference operator*() const
  {
    It tmp = current;
    --tmp;
    return *tmp;
  }
  reverse_iterator &operator++()
  {
    --current;
    return *this;
  }
  reverse_iterator operator++(int)
  {
    reverse_iterator tmp(*this);
    --current;
    return tmp;
  }
  reverse_iterator &operator--()
  {
    ++current;
    return *this;
  }
  reverse_iterator &operator+=(difference_type n)
  {
    current -= n;
    return *this;
  }
  reverse_iterator &operator-=(difference_type n)
  {
    current += n;
    return *this;
  }
  reverse_iterator operator+(difference_type n) const
  {
    return reverse_iterator(current - n);
  }
  reverse_iterator operator-(difference_type n) const
  {
    return reverse_iterator(current + n);
  }
  bool operator==(const reverse_iterator &o) const { return current == o.current; }
  bool operator!=(const reverse_iterator &o) const { return current != o.current; }
};
template <class It>
struct reverse_iterator<It *>
{
  typedef ptrdiff_t difference_type;
  typedef typename remove_cv<It>::type value_type;
  typedef It *pointer;
  typedef It &reference;
  It *current;

  reverse_iterator() : current(nullptr) {}
  explicit reverse_iterator(It *it) : current(it) {}
  It *base() const { return current; }
  reference operator*() const { return *(current - 1); }
  reverse_iterator &operator++()
  {
    --current;
    return *this;
  }
  reverse_iterator operator++(int)
  {
    reverse_iterator tmp(*this);
    --current;
    return tmp;
  }
  reverse_iterator &operator--()
  {
    ++current;
    return *this;
  }
  reverse_iterator &operator+=(difference_type n)
  {
    current -= n;
    return *this;
  }
  reverse_iterator &operator-=(difference_type n)
  {
    current += n;
    return *this;
  }
  reverse_iterator operator+(difference_type n) const
  {
    return reverse_iterator(current - n);
  }
  reverse_iterator operator-(difference_type n) const
  {
    return reverse_iterator(current + n);
  }
  difference_type operator-(const reverse_iterator &o) const
  {
    return o.current - current;
  }
  bool operator==(const reverse_iterator &o) const { return current == o.current; }
  bool operator!=(const reverse_iterator &o) const { return current != o.current; }
};

/* ---- type name helper used in a few tests ---- */
template <class T>
T *__csos_addr(T &v) noexcept { return &v; }

/* ---- string ---- */
class string
{
  char *data_;
  size_t size_;
  size_t cap_;

  static size_t cstrlen(const char *s)
  {
    size_t n = 0;
    while (s && s[n])
      ++n;
    return n;
  }
  static void copy_bytes(char *dst, const char *src, size_t n)
  {
    for (size_t i = 0; i < n; ++i)
      dst[i] = src[i];
  }
  static void fail() { __builtin_abort(); }

  void reserve_internal(size_t n)
  {
    if (n <= cap_)
      return;
    size_t nc = cap_ ? cap_ * 2 : 16;
    while (nc < n)
      nc *= 2;
    char *p = static_cast<char *>(::operator new(nc + 1));
    if (!p)
      fail();
    if (data_)
    {
      copy_bytes(p, data_, size_);
      ::operator delete(data_);
    }
    data_ = p;
    cap_ = nc;
    data_[size_] = '\0';
  }
  void assign_range(const char *s, size_t n)
  {
    if (!s)
      n = 0;
    reserve_internal(n);
    if (n)
      copy_bytes(data_, s, n);
    size_ = n;
    if (data_)
      data_[size_] = '\0';
  }

public:
  typedef char value_type;
  typedef size_t size_type;
  typedef ptrdiff_t difference_type;
  typedef char *iterator;
  typedef const char *const_iterator;
  typedef char &reference;
  typedef const char &const_reference;

  static const size_type npos = static_cast<size_type>(-1);

  string() noexcept : data_(nullptr), size_(0), cap_(0) {}
  string(const char *s) : data_(nullptr), size_(0), cap_(0) { assign_range(s, cstrlen(s)); }
  string(const char *s, size_type n) : data_(nullptr), size_(0), cap_(0) { assign_range(s, n); }
  string(const string &o) : data_(nullptr), size_(0), cap_(0) { assign_range(o.c_str(), o.size()); }
  string(string &&o) noexcept : data_(o.data_), size_(o.size_), cap_(o.cap_)
  {
    o.data_ = nullptr;
    o.size_ = 0;
    o.cap_ = 0;
  }
  string(size_type n, char c) : data_(nullptr), size_(0), cap_(0)
  {
    reserve_internal(n);
    for (size_type i = 0; i < n; ++i)
      data_[i] = c;
    size_ = n;
    if (data_)
      data_[size_] = '\0';
  }
  string(std::initializer_list<char> il) : data_(nullptr), size_(0), cap_(0)
  {
    reserve_internal(il.size());
    size_type i = 0;
    for (const char *p = il.begin(); p != il.end(); ++p)
      data_[i++] = *p;
    size_ = i;
    if (data_)
      data_[size_] = '\0';
  }
  ~string()
  {
    if (data_)
      ::operator delete(data_);
  }

  string &operator=(const string &o)
  {
    if (this != &o)
      assign_range(o.c_str(), o.size());
    return *this;
  }
  string &operator=(string &&o) noexcept
  {
    if (this != &o)
    {
      if (data_)
        ::operator delete(data_);
      data_ = o.data_;
      size_ = o.size_;
      cap_ = o.cap_;
      o.data_ = nullptr;
      o.size_ = 0;
      o.cap_ = 0;
    }
    return *this;
  }
  string &operator=(const char *s)
  {
    assign_range(s, cstrlen(s));
    return *this;
  }
  string &operator=(char c)
  {
    assign_range(&c, 1);
    return *this;
  }

  const char *c_str() const noexcept { return data_ ? data_ : ""; }
  const char *data() const noexcept { return c_str(); }
  char *data() noexcept { return data_; }
  size_type size() const noexcept { return size_; }
  size_type length() const noexcept { return size_; }
  bool empty() const noexcept { return size_ == 0; }
  size_type capacity() const noexcept { return cap_; }
  void clear() noexcept
  {
    size_ = 0;
    if (data_)
      data_[0] = '\0';
  }
  void reserve(size_type n) { reserve_internal(n); }
  void shrink_to_fit() {}
  void resize(size_type n)
  {
    if (n > size_)
    {
      reserve_internal(n);
      for (size_type i = size_; i < n; ++i)
        data_[i] = '\0';
      size_ = n;
      if (data_)
        data_[size_] = '\0';
    }
    else
    {
      size_ = n;
      if (data_)
        data_[size_] = '\0';
    }
  }
  void resize(size_type n, char c)
  {
    if (n > size_)
    {
      reserve_internal(n);
      for (size_type i = size_; i < n; ++i)
        data_[i] = c;
      size_ = n;
      if (data_)
        data_[size_] = '\0';
    }
    else
    {
      size_ = n;
      if (data_)
        data_[size_] = '\0';
    }
  }
  void push_back(char c)
  {
    reserve_internal(size_ + 1);
    data_[size_++] = c;
    data_[size_] = '\0';
  }
  void pop_back()
  {
    if (size_)
    {
      --size_;
      data_[size_] = '\0';
    }
  }
  char &operator[](size_type i) { return data_[i]; }
  const char &operator[](size_type i) const { return c_str()[i]; }
  char &at(size_type i) { return (*this)[i]; }
  const char &at(size_type i) const { return (*this)[i]; }
  char &front() { return data_[0]; }
  const char &front() const { return c_str()[0]; }
  char &back() { return data_[size_ - 1]; }
  const char &back() const { return c_str()[size_ - 1]; }

  iterator begin() noexcept { return data_ ? data_ : const_cast<char *>(""); }
  iterator end() noexcept { return begin() + size_; }
  const_iterator begin() const noexcept { return c_str(); }
  const_iterator end() const noexcept { return c_str() + size_; }
  const_iterator cbegin() const noexcept { return begin(); }
  const_iterator cend() const noexcept { return end(); }
  typedef std::reverse_iterator<iterator> reverse_iterator;
  typedef std::reverse_iterator<const_iterator> const_reverse_iterator;
  typedef std::reverse_iterator<const char *> reverse_iterator_base;
  reverse_iterator rbegin() noexcept { return reverse_iterator(end()); }
  reverse_iterator rend() noexcept { return reverse_iterator(begin()); }
  const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
  const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }

  string &append(const char *s, size_type n)
  {
    if (n)
    {
      reserve_internal(size_ + n);
      copy_bytes(data_ + size_, s, n);
      size_ += n;
      data_[size_] = '\0';
    }
    return *this;
  }
  string &append(const char *s) { return append(s, cstrlen(s)); }
  string &append(const string &s) { return append(s.c_str(), s.size()); }
  string &append(size_type n, char c)
  {
    reserve_internal(size_ + n);
    for (size_type i = 0; i < n; ++i)
      data_[size_ + i] = c;
    size_ += n;
    data_[size_] = '\0';
    return *this;
  }
  string &operator+=(const string &s) { return append(s); }
  string &operator+=(const char *s) { return append(s); }
  string &operator+=(char c)
  {
    push_back(c);
    return *this;
  }

  string &insert(size_type pos, const char *s, size_type n)
  {
    if (pos > size_)
      pos = size_;
    reserve_internal(size_ + n);
    for (size_type i = size_; i > pos; --i)
      data_[i + n - 1] = data_[i - 1];
    for (size_type i = 0; i < n; ++i)
      data_[pos + i] = s[i];
    size_ += n;
    data_[size_] = '\0';
    return *this;
  }
  string &insert(size_type pos, const char *s) { return insert(pos, s, cstrlen(s)); }
  string &insert(size_type pos, const string &s) { return insert(pos, s.c_str(), s.size()); }
  string &insert(size_type pos, size_type n, char c)
  {
    if (pos > size_)
      pos = size_;
    reserve_internal(size_ + n);
    for (size_type i = size_; i > pos; --i)
      data_[i + n - 1] = data_[i - 1];
    for (size_type i = 0; i < n; ++i)
      data_[pos + i] = c;
    size_ += n;
    data_[size_] = '\0';
    return *this;
  }
  iterator insert(const_iterator pos, char c)
  {
    size_type idx = static_cast<size_type>(pos - c_str());
    insert(idx, 1, c);
    return begin() + idx;
  }
  string &erase(size_type pos = 0, size_type n = npos)
  {
    if (pos > size_)
      pos = size_;
    if (n > size_ - pos)
      n = size_ - pos;
    for (size_type i = pos; i + n < size_; ++i)
      data_[i] = data_[i + n];
    size_ -= n;
    if (data_)
      data_[size_] = '\0';
    return *this;
  }
  iterator erase(const_iterator pos)
  {
    size_type idx = static_cast<size_type>(pos - c_str());
    erase(idx, 1);
    return begin() + idx;
  }
  iterator erase(const_iterator first, const_iterator last)
  {
    size_type idx = static_cast<size_type>(first - c_str());
    size_type n = static_cast<size_type>(last - first);
    erase(idx, n);
    return begin() + idx;
  }
  string &replace(size_type pos, size_type n, const char *s, size_type sn)
  {
    erase(pos, n);
    insert(pos, s, sn);
    return *this;
  }
  string &replace(size_type pos, size_type n, const string &s)
  {
    return replace(pos, n, s.c_str(), s.size());
  }
  string &replace(size_type pos, size_type n, const char *s)
  {
    return replace(pos, n, s, cstrlen(s));
  }

  string substr(size_type pos = 0, size_type n = npos) const
  {
    if (pos > size_)
      pos = size_;
    if (n > size_ - pos)
      n = size_ - pos;
    return string(c_str() + pos, n);
  }

  size_type find(const char *s, size_type pos = 0) const
  {
    size_t n = cstrlen(s);
    if (n == 0)
      return pos <= size_ ? pos : npos;
    if (pos > size_ || n > size_ - pos)
      return npos;
    for (size_type i = pos; i + n <= size_; ++i)
    {
      size_type j = 0;
      while (j < n && c_str()[i + j] == s[j])
        ++j;
      if (j == n)
        return i;
    }
    return npos;
  }
  size_type find(const string &s, size_type pos = 0) const
  {
    return find(s.c_str(), pos);
  }
  size_type find(char c, size_type pos = 0) const
  {
    for (size_type i = pos; i < size_; ++i)
      if (c_str()[i] == c)
        return i;
    return npos;
  }
  size_type rfind(const char *s, size_type pos = npos) const
  {
    size_t n = cstrlen(s);
    if (n == 0)
      return pos < size_ ? pos : size_;
    if (n > size_)
      return npos;
    size_type top = size_ - n;
    if (pos < top)
      top = pos;
    for (size_type i = top + 1; i-- > 0;)
    {
      size_type j = 0;
      while (j < n && c_str()[i + j] == s[j])
        ++j;
      if (j == n)
        return i;
    }
    return npos;
  }
  size_type rfind(const string &s, size_type pos = npos) const { return rfind(s.c_str(), pos); }
  size_type rfind(char c, size_type pos = npos) const
  {
    if (size_ == 0)
      return npos;
    size_type i = pos >= size_ ? size_ - 1 : pos;
    for (;;)
    {
      if (c_str()[i] == c)
        return i;
      if (i == 0)
        break;
      --i;
    }
    return npos;
  }
  size_type find_first_of(const char *s, size_type pos = 0) const
  {
    for (size_type i = pos; i < size_; ++i)
      for (const char *p = s; *p; ++p)
        if (c_str()[i] == *p)
          return i;
    return npos;
  }
  size_type find_first_of(const string &s, size_type pos = 0) const
  {
    return find_first_of(s.c_str(), pos);
  }
  size_type find_first_of(char c, size_type pos = 0) const { return find(c, pos); }
  size_type find_last_of(const char *s, size_type pos = npos) const
  {
    if (size_ == 0)
      return npos;
    size_type i = pos >= size_ ? size_ - 1 : pos;
    for (;;)
    {
      for (const char *p = s; *p; ++p)
        if (c_str()[i] == *p)
          return i;
      if (i == 0)
        break;
      --i;
    }
    return npos;
  }
  size_type find_last_of(const string &s, size_type pos = npos) const
  {
    return find_last_of(s.c_str(), pos);
  }
  size_type find_first_not_of(const char *s, size_type pos = 0) const
  {
    for (size_type i = pos; i < size_; ++i)
    {
      bool found = false;
      for (const char *p = s; *p; ++p)
        if (c_str()[i] == *p)
          found = true;
      if (!found)
        return i;
    }
    return npos;
  }
  size_type find_first_not_of(char c, size_type pos = 0) const
  {
    for (size_type i = pos; i < size_; ++i)
      if (c_str()[i] != c)
        return i;
    return npos;
  }
  size_type find_last_not_of(const char *s, size_type pos = npos) const
  {
    if (size_ == 0)
      return npos;
    size_type i = pos >= size_ ? size_ - 1 : pos;
    for (;;)
    {
      bool found = false;
      for (const char *p = s; *p; ++p)
        if (c_str()[i] == *p)
          found = true;
      if (!found)
        return i;
      if (i == 0)
        break;
      --i;
    }
    return npos;
  }

  int compare(const string &o) const;
  int compare(const char *s) const;

  void swap(string &o) noexcept
  {
    std::swap(data_, o.data_);
    std::swap(size_, o.size_);
    std::swap(cap_, o.cap_);
  }
};

inline int string::compare(const string &o) const
{
  size_t n = size_ < o.size_ ? size_ : o.size_;
  for (size_t i = 0; i < n; ++i)
  {
    unsigned char a = static_cast<unsigned char>(c_str()[i]);
    unsigned char b = static_cast<unsigned char>(o.c_str()[i]);
    if (a != b)
      return a < b ? -1 : 1;
  }
  if (size_ == o.size_)
    return 0;
  return size_ < o.size_ ? -1 : 1;
}
inline int string::compare(const char *s) const
{
  return compare(string(s ? s : ""));
}

inline bool operator==(const string &a, const string &b) { return a.compare(b) == 0; }
inline bool operator!=(const string &a, const string &b) { return a.compare(b) != 0; }
inline bool operator<(const string &a, const string &b) { return a.compare(b) < 0; }
inline bool operator>(const string &a, const string &b) { return a.compare(b) > 0; }
inline bool operator<=(const string &a, const string &b) { return a.compare(b) <= 0; }
inline bool operator>=(const string &a, const string &b) { return a.compare(b) >= 0; }
inline bool operator==(const string &a, const char *b) { return a.compare(b) == 0; }
inline bool operator!=(const string &a, const char *b) { return a.compare(b) != 0; }
inline bool operator==(const char *a, const string &b) { return b.compare(a) == 0; }
inline bool operator!=(const char *a, const string &b) { return b.compare(a) != 0; }

inline string operator+(const string &a, const string &b)
{
  string r(a);
  r.append(b);
  return r;
}
inline string operator+(const string &a, const char *b)
{
  string r(a);
  r.append(b ? b : "");
  return r;
}
inline string operator+(const char *a, const string &b)
{
  string r(a ? a : "");
  r.append(b);
  return r;
}
inline string operator+(const string &a, char b)
{
  string r(a);
  r.push_back(b);
  return r;
}
inline string operator+(char a, const string &b)
{
  string r(1, a);
  r.append(b);
  return r;
}

/* ---- algorithm ---- */
template <class It, class T>
It find(It first, It last, const T &value)
{
  for (; first != last; ++first)
    if (*first == value)
      return first;
  return last;
}
template <class It, class Pred>
It find_if(It first, It last, Pred pred)
{
  for (; first != last; ++first)
    if (pred(*first))
      return first;
  return last;
}
template <class It, class T>
ptrdiff_t count(It first, It last, const T &value)
{
  ptrdiff_t n = 0;
  for (; first != last; ++first)
    if (*first == value)
      ++n;
  return n;
}
template <class In, class Out>
Out copy(In first, In last, Out dst)
{
  for (; first != last; ++first, ++dst)
    *dst = *first;
  return dst;
}
template <class In, class Out>
Out copy_backward(In first, In last, Out dst)
{
  while (first != last)
  {
    --last;
    --dst;
    *dst = *last;
  }
  return dst;
}
template <class Bidir>
void reverse(Bidir first, Bidir last)
{
  while (first != last)
  {
    --last;
    if (first == last)
      break;
    std::swap(*first, *last);
    ++first;
  }
}
template <class In1, class In2>
bool equal(In1 first, In1 last, In2 second)
{
  for (; first != last; ++first, ++second)
    if (!(*first == *second))
      return false;
  return true;
}
template <class T>
const T &max(const T &a, const T &b) { return (a < b) ? b : a; }
template <class T, class Cmp>
const T &max(const T &a, const T &b, Cmp cmp) { return cmp(a, b) ? b : a; }
template <class T>
const T &min(const T &a, const T &b) { return (b < a) ? b : a; }
template <class T, class Cmp>
const T &min(const T &a, const T &b, Cmp cmp) { return cmp(b, a) ? b : a; }
template <class It>
It min_element(It first, It last)
{
  if (first == last)
    return last;
  It best = first;
  for (++first; first != last; ++first)
    if (*first < *best)
      best = first;
  return best;
}
template <class It, class Cmp>
It min_element(It first, It last, Cmp cmp)
{
  if (first == last)
    return last;
  It best = first;
  for (++first; first != last; ++first)
    if (cmp(*first, *best))
      best = first;
  return best;
}
template <class It>
It max_element(It first, It last)
{
  if (first == last)
    return last;
  It best = first;
  for (++first; first != last; ++first)
    if (*best < *first)
      best = first;
  return best;
}
template <class It, class Cmp>
It max_element(It first, It last, Cmp cmp)
{
  if (first == last)
    return last;
  It best = first;
  for (++first; first != last; ++first)
    if (cmp(*best, *first))
      best = first;
  return best;
}
template <class Bidir, class Cmp>
void __csos_insertion_sort(Bidir first, Bidir last, Cmp cmp)
{
  for (Bidir i = first; i != last; ++i)
  {
    auto v = *i;
    Bidir j = i;
    while (j != first)
    {
      Bidir p = j;
      --p;
      if (!cmp(v, *p))
        break;
      *j = *p;
      j = p;
    }
    *j = v;
  }
}
template <class RandomIt, class Cmp>
void __csos_sift_down(RandomIt first, ptrdiff_t root, ptrdiff_t n, Cmp &cmp)
{
  for (;;)
  {
    ptrdiff_t child = root * 2 + 1;
    if (child >= n)
      break;
    if (child + 1 < n && cmp(first[child], first[child + 1]))
      ++child;
    if (!cmp(first[root], first[child]))
      break;
    std::swap(first[root], first[child]);
    root = child;
  }
}
template <class RandomIt, class Cmp>
void __csos_sort(RandomIt first, RandomIt last, Cmp cmp)
{
  ptrdiff_t n = last - first;
  if (n < 2)
    return;
  for (ptrdiff_t i = n / 2 - 1; i >= 0; --i)
    __csos_sift_down(first, i, n, cmp);
  for (ptrdiff_t i = n - 1; i > 0; --i)
  {
    std::swap(first[0], first[i]);
    __csos_sift_down(first, 0, i, cmp);
  }
}
template <class T>
struct __csos_less_pair
{
  bool operator()(const T &a, const T &b) const { return a < b; }
};
template <class It>
void sort(It first, It last)
{
  __csos_sort(first, last, __csos_less_pair<typename remove_reference<decltype(*first)>::type>());
}
template <class It, class Cmp>
void sort(It first, It last, Cmp cmp)
{
  __csos_sort(first, last, cmp);
}
template <class It, class Cmp>
void stable_sort(It first, It last, Cmp cmp)
{
  __csos_insertion_sort(first, last, cmp);
}
template <class It>
void stable_sort(It first, It last)
{
  __csos_insertion_sort(first, last, __csos_less_pair<typename remove_reference<decltype(*first)>::type>());
}
template <class It, class T>
void fill(It first, It last, const T &val)
{
  for (; first != last; ++first)
    *first = val;
}
template <class It, class T>
void fill_n(It first, ptrdiff_t n, const T &val)
{
  for (ptrdiff_t i = 0; i < n; ++i, ++first)
    *first = val;
}
template <class It, class Pred>
It remove_if(It first, It last, Pred pred)
{
  It out = first;
  for (; first != last; ++first)
    if (!pred(*first))
    {
      if (out != first)
        *out = *first;
      ++out;
    }
  return out;
}
template <class It, class T>
It remove(It first, It last, const T &value)
{
  It out = first;
  for (; first != last; ++first)
    if (!(*first == value))
    {
      if (out != first)
        *out = *first;
      ++out;
    }
  return out;
}
template <class It, class T>
It lower_bound(It first, It last, const T &value)
{
  while (first != last)
  {
    auto mid = first + (last - first) / 2;
    if (*mid < value)
      first = mid + 1;
    else
      last = mid;
  }
  return first;
}
template <class It, class T, class Cmp>
It lower_bound(It first, It last, const T &value, Cmp cmp)
{
  while (first != last)
  {
    auto mid = first + (last - first) / 2;
    if (cmp(*mid, value))
      first = mid + 1;
    else
      last = mid;
  }
  return first;
}
template <class It, class T>
It upper_bound(It first, It last, const T &value)
{
  while (first != last)
  {
    auto mid = first + (last - first) / 2;
    if (value < *mid)
      last = mid;
    else
      first = mid + 1;
  }
  return first;
}
template <class It, class T, class Cmp>
It upper_bound(It first, It last, const T &value, Cmp cmp)
{
  while (first != last)
  {
    auto mid = first + (last - first) / 2;
    if (cmp(value, *mid))
      last = mid;
    else
      first = mid + 1;
  }
  return first;
}
template <class In1, class In2, class Out>
Out set_union(In1 f1, In1 l1, In2 f2, In2 l2, Out out)
{
  while (f1 != l1 && f2 != l2)
  {
    if (*f1 < *f2)
      *out++ = *f1++;
    else if (*f2 < *f1)
      *out++ = *f2++;
    else
    {
      *out++ = *f1++;
      ++f2;
    }
  }
  while (f1 != l1)
    *out++ = *f1++;
  while (f2 != l2)
    *out++ = *f2++;
  return out;
}

/* ---- vector ---- */
template <class T>
class vector
{
  T *data_;
  size_t size_;
  size_t cap_;
  static void fail() { __builtin_abort(); }
  void ensure(size_t n)
  {
    if (n <= cap_)
      return;
    size_t nc = cap_ ? cap_ * 2 : 4;
    while (nc < n)
      nc *= 2;
    T *p = static_cast<T *>(::operator new(nc * sizeof(T)));
    if (!p)
      fail();
    for (size_t i = 0; i < size_; ++i)
      new (p + i) T(std::move(data_[i]));
    for (size_t i = 0; i < size_; ++i)
      data_[i].~T();
    ::operator delete(data_);
    data_ = p;
    cap_ = nc;
  }
  void destroy_all()
  {
    for (size_t i = 0; i < size_; ++i)
      data_[i].~T();
  }

public:
  typedef T value_type;
  typedef size_t size_type;
  typedef ptrdiff_t difference_type;
  typedef T *iterator;
  typedef const T *const_iterator;
  typedef std::reverse_iterator<T *> reverse_iterator;
  typedef std::reverse_iterator<const T *> const_reverse_iterator;
  typedef T &reference;
  typedef const T &const_reference;

  vector() noexcept : data_(nullptr), size_(0), cap_(0) {}
  explicit vector(size_type n) : data_(nullptr), size_(0), cap_(0)
  {
    ensure(n);
    for (size_type i = 0; i < n; ++i)
      new (data_ + i) T();
    size_ = n;
  }
  vector(size_type n, const T &val) : data_(nullptr), size_(0), cap_(0)
  {
    ensure(n);
    for (size_type i = 0; i < n; ++i)
      new (data_ + i) T(val);
    size_ = n;
  }
  vector(std::initializer_list<T> il) : data_(nullptr), size_(0), cap_(0)
  {
    ensure(il.size());
    for (const T *p = il.begin(); p != il.end(); ++p)
      new (data_ + size_++) T(*p);
  }
  template <class It>
  vector(It first, It last) : data_(nullptr), size_(0), cap_(0)
  {
    for (; first != last; ++first)
      push_back(*first);
  }
  vector(const vector &o) : data_(nullptr), size_(0), cap_(0)
  {
    ensure(o.size_);
    for (size_t i = 0; i < o.size_; ++i)
      new (data_ + i) T(o.data_[i]);
    size_ = o.size_;
  }
  vector(vector &&o) noexcept : data_(o.data_), size_(o.size_), cap_(o.cap_)
  {
    o.data_ = nullptr;
    o.size_ = 0;
    o.cap_ = 0;
  }
  ~vector()
  {
    destroy_all();
    if (data_)
      ::operator delete(data_);
  }

  vector &operator=(const vector &o)
  {
    if (this != &o)
    {
      assign(o.begin(), o.end());
    }
    return *this;
  }
  vector &operator=(vector &&o) noexcept
  {
    if (this != &o)
    {
      destroy_all();
      if (data_)
        ::operator delete(data_);
      size_ = 0;
      data_ = o.data_;
      size_ = o.size_;
      cap_ = o.cap_;
      o.data_ = nullptr;
      o.size_ = 0;
      o.cap_ = 0;
    }
    return *this;
  }
  template <class It>
  void assign(It first, It last)
  {
    clear();
    for (; first != last; ++first)
      push_back(*first);
  }
  void assign(size_type n, const T &val)
  {
    clear();
    reserve(n);
    for (size_type i = 0; i < n; ++i)
      new (data_ + i) T(val);
    size_ = n;
  }
  void reserve(size_type n) { ensure(n); }
  size_type capacity() const noexcept { return cap_; }
  size_type size() const noexcept { return size_; }
  bool empty() const noexcept { return size_ == 0; }
  T *data() noexcept { return data_; }
  const T *data() const noexcept { return data_; }
  iterator begin() noexcept { return data_; }
  iterator end() noexcept { return data_ + size_; }
  const_iterator begin() const noexcept { return data_; }
  const_iterator end() const noexcept { return data_ + size_; }
  const_iterator cbegin() const noexcept { return data_; }
  const_iterator cend() const noexcept { return data_ + size_; }
  reverse_iterator rbegin() noexcept { return reverse_iterator(end()); }
  reverse_iterator rend() noexcept { return reverse_iterator(begin()); }
  const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
  const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }
  T &operator[](size_type i) { return data_[i]; }
  const T &operator[](size_type i) const { return data_[i]; }
  T &at(size_type i) { return data_[i]; }
  const T &at(size_type i) const { return data_[i]; }
  T &front() { return data_[0]; }
  const T &front() const { return data_[0]; }
  T &back() { return data_[size_ - 1]; }
  const T &back() const { return data_[size_ - 1]; }

  void clear() noexcept
  {
    destroy_all();
    size_ = 0;
  }
  void push_back(const T &v)
  {
    ensure(size_ + 1);
    new (data_ + size_) T(v);
    ++size_;
  }
  void push_back(T &&v)
  {
    ensure(size_ + 1);
    new (data_ + size_) T(std::move(v));
    ++size_;
  }
  template <class... Args>
  T &emplace_back(Args &&...args)
  {
    ensure(size_ + 1);
    new (data_ + size_) T(std::forward<Args>(args)...);
    return data_[size_++];
  }
  void pop_back()
  {
    if (size_)
    {
      --size_;
      data_[size_].~T();
    }
  }
  void resize(size_type n)
  {
    if (n < size_)
    {
      for (size_type i = n; i < size_; ++i)
        data_[i].~T();
      size_ = n;
    }
    else if (n > size_)
    {
      ensure(n);
      for (size_type i = size_; i < n; ++i)
        new (data_ + i) T();
      size_ = n;
    }
  }
  void resize(size_type n, const T &val)
  {
    if (n < size_)
    {
      for (size_type i = n; i < size_; ++i)
        data_[i].~T();
      size_ = n;
    }
    else if (n > size_)
    {
      ensure(n);
      for (size_type i = size_; i < n; ++i)
        new (data_ + i) T(val);
      size_ = n;
    }
  }
  iterator insert(const_iterator pos, const T &v)
  {
    size_type idx = static_cast<size_type>(pos - data_);
    if (idx > size_)
      idx = size_;
    T tmp(v);
    if (size_ == cap_)
      ensure(size_ + 1);
    if (idx < size_)
    {
      new (data_ + size_) T(std::move(data_[size_ - 1]));
      for (size_type i = size_ - 1; i > idx; --i)
        data_[i] = std::move(data_[i - 1]);
      data_[idx] = std::move(tmp);
    }
    else
    {
      new (data_ + size_) T(std::move(tmp));
    }
    ++size_;
    return data_ + idx;
  }
  iterator insert(const_iterator pos, T &&v)
  {
    size_type idx = static_cast<size_type>(pos - data_);
    if (idx > size_)
      idx = size_;
    if (size_ == cap_)
      ensure(size_ + 1);
    if (idx < size_)
    {
      new (data_ + size_) T(std::move(data_[size_ - 1]));
      for (size_type i = size_ - 1; i > idx; --i)
        data_[i] = std::move(data_[i - 1]);
      data_[idx] = std::move(v);
    }
    else
      new (data_ + size_) T(std::move(v));
    ++size_;
    return data_ + idx;
  }
  template <class... Args>
  iterator emplace(const_iterator pos, Args &&...args)
  {
    return insert(pos, T(std::forward<Args>(args)...));
  }
  template <class It>
  iterator insert(const_iterator pos, It first, It last)
  {
    size_type idx = static_cast<size_type>(pos - data_);
    if (idx > size_)
      idx = size_;
    vector<T> vals;
    for (; first != last; ++first)
      vals.push_back(*first);
    size_type n = vals.size();
    if (n == 0)
      return data_ + idx;
    ensure(size_ + n);
    for (size_type i = size_; i > idx; --i)
    {
      new (data_ + i + n - 1) T(std::move(data_[i - 1]));
      data_[i - 1].~T();
    }
    for (size_type i = 0; i < n; ++i)
      new (data_ + idx + i) T(std::move(vals[i]));
    size_ += n;
    return data_ + idx;
  }
  iterator insert(const_iterator pos, size_type n, const T &v)
  {
    size_type idx = static_cast<size_type>(pos - data_);
    if (idx > size_)
      idx = size_;
    if (n == 0)
      return data_ + idx;
    T tmp(v);
    ensure(size_ + n);
    for (size_type i = size_; i > idx; --i)
    {
      new (data_ + i + n - 1) T(std::move(data_[i - 1]));
      data_[i - 1].~T();
    }
    for (size_type i = 0; i < n; ++i)
      new (data_ + idx + i) T(tmp);
    size_ += n;
    return data_ + idx;
  }
  iterator erase(const_iterator pos)
  {
    size_type idx = static_cast<size_type>(pos - data_);
    if (idx >= size_)
      return data_ + size_;
    for (size_type i = idx; i + 1 < size_; ++i)
      data_[i] = std::move(data_[i + 1]);
    --size_;
    data_[size_].~T();
    return data_ + idx;
  }
  iterator erase(const_iterator first, const_iterator last)
  {
    size_type i = static_cast<size_type>(first - data_);
    size_type j = static_cast<size_type>(last - data_);
    if (j > size_)
      j = size_;
    size_type n = j > i ? j - i : 0;
    for (size_type k = i; k + n < size_; ++k)
      data_[k] = std::move(data_[k + n]);
    for (size_type k = size_ - n; k < size_; ++k)
      data_[k].~T();
    size_ -= n;
    return data_ + i;
  }
  void swap(vector &o) noexcept
  {
    std::swap(data_, o.data_);
    std::swap(size_, o.size_);
    std::swap(cap_, o.cap_);
  }
};

/* ---- array ---- */
template <class T, size_t N>
struct array
{
  T _elems[N ? N : 1];
  typedef T value_type;
  typedef T *iterator;
  typedef const T *const_iterator;
  typedef std::reverse_iterator<T *> reverse_iterator;
  typedef std::reverse_iterator<const T *> const_reverse_iterator;
  typedef T &reference;
  typedef const T &const_reference;
  typedef size_t size_type;
  typedef ptrdiff_t difference_type;

  iterator begin() noexcept { return _elems; }
  iterator end() noexcept { return _elems + N; }
  const_iterator begin() const noexcept { return _elems; }
  const_iterator end() const noexcept { return _elems + N; }
  const_iterator cbegin() const noexcept { return _elems; }
  const_iterator cend() const noexcept { return _elems + N; }
  reverse_iterator rbegin() noexcept { return reverse_iterator(end()); }
  reverse_iterator rend() noexcept { return reverse_iterator(begin()); }
  const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
  const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }
  T &operator[](size_type i) { return _elems[i]; }
  const T &operator[](size_type i) const { return _elems[i]; }
  T &at(size_type i) { return _elems[i]; }
  const T &at(size_type i) const { return _elems[i]; }
  T &front() { return _elems[0]; }
  const T &front() const { return _elems[0]; }
  T &back() { return _elems[N - 1]; }
  const T &back() const { return _elems[N - 1]; }
  T *data() noexcept { return _elems; }
  const T *data() const noexcept { return _elems; }
  constexpr size_type size() const noexcept { return N; }
  constexpr bool empty() const noexcept { return N == 0; }
  constexpr size_type max_size() const noexcept { return N; }
  void fill(const T &v)
  {
    for (size_t i = 0; i < N; ++i)
      _elems[i] = v;
  }
  void swap(array &o)
  {
    for (size_t i = 0; i < N; ++i)
      std::swap(_elems[i], o._elems[i]);
  }
};

/* ---- simple list ---- */
template <class T>
class list
{
public:
  struct Node
  {
    T value;
    Node *prev;
    Node *next;
    template <class... A>
    Node(A &&...a) : value(std::forward<A>(a)...), prev(nullptr), next(nullptr) {}
  };
  class iterator
  {
  public:
    typedef T value_type;
    typedef ptrdiff_t difference_type;
    typedef T *pointer;
    typedef T &reference;
    Node *p;
    iterator() : p(nullptr) {}
    explicit iterator(Node *n) : p(n) {}
    T &operator*() const { return p->value; }
    T *operator->() const { return &p->value; }
    iterator &operator++() { p = p->next; return *this; }
    iterator operator++(int) { iterator t(*this); p = p->next; return t; }
    iterator &operator--() { p = p->prev; return *this; }
    bool operator==(const iterator &o) const { return p == o.p; }
    bool operator!=(const iterator &o) const { return p != o.p; }
  };
  class const_iterator
  {
  public:
    typedef T value_type;
    typedef ptrdiff_t difference_type;
    typedef const T *pointer;
    typedef const T &reference;
    const Node *p;
    const_iterator() : p(nullptr) {}
    explicit const_iterator(const Node *n) : p(n) {}
    const T &operator*() const { return p->value; }
    const T *operator->() const { return &p->value; }
    const_iterator &operator++() { p = p->next; return *this; }
    const_iterator operator++(int) { const_iterator t(*this); p = p->next; return t; }
    const_iterator &operator--() { p = p->prev; return *this; }
    bool operator==(const const_iterator &o) const { return p == o.p; }
    bool operator!=(const const_iterator &o) const { return p != o.p; }
  };

private:
  Node head_;
  size_t size_;

  static void fail() { __builtin_abort(); }

public:
  list() : size_(0)
  {
    head_.prev = &head_;
    head_.next = &head_;
  }
  list(size_t n, const T &v) : size_(0)
  {
    head_.prev = &head_;
    head_.next = &head_;
    for (size_t i = 0; i < n; ++i)
      push_back(v);
  }
  list(std::initializer_list<T> il) : size_(0)
  {
    head_.prev = &head_;
    head_.next = &head_;
    for (const T *p = il.begin(); p != il.end(); ++p)
      push_back(*p);
  }
  list(const list &o) : size_(0)
  {
    head_.prev = &head_;
    head_.next = &head_;
    for (const T &v : o)
      push_back(v);
  }
  list(list &&o) noexcept : size_(0)
  {
    head_.prev = &head_;
    head_.next = &head_;
    swap(o);
  }
  ~list() { clear(); }

  list &operator=(const list &o)
  {
    if (this != &o)
    {
      clear();
      for (const T &v : o)
        push_back(v);
    }
    return *this;
  }
  list &operator=(list &&o) noexcept
  {
    if (this != &o)
    {
      clear();
      swap(o);
    }
    return *this;
  }
  void clear()
  {
    Node *p = head_.next;
    while (p != &head_)
    {
      Node *n = p->next;
      delete p;
      p = n;
    }
    head_.prev = &head_;
    head_.next = &head_;
    size_ = 0;
  }
  bool empty() const noexcept { return size_ == 0; }
  size_t size() const noexcept { return size_; }
  iterator begin() { return iterator(head_.next); }
  iterator end() { return iterator(&head_); }
  const_iterator begin() const { return const_iterator(head_.next); }
  const_iterator end() const { return const_iterator(&head_); }
  iterator insert(iterator pos, const T &v)
  {
    Node *n = new Node(v);
    n->next = pos.p;
    n->prev = pos.p->prev;
    pos.p->prev->next = n;
    pos.p->prev = n;
    ++size_;
    return iterator(n);
  }
  void push_back(const T &v) { insert(end(), v); }
  void push_front(const T &v) { insert(begin(), v); }
  void pop_front()
  {
    if (!empty())
    {
      iterator it = begin();
      erase(it);
    }
  }
  iterator erase(iterator pos)
  {
    Node *n = pos.p;
    if (n == &head_)
      return pos;
    Node *next = n->next;
    n->prev->next = n->next;
    n->next->prev = n->prev;
    delete n;
    --size_;
    return iterator(next);
  }
  void swap(list &o)
  {
    if (size_ == 0 && o.size_ == 0)
      return;
    // Rebuild by splicing nodes.
    Node *a = head_.next;
    Node *ae = &head_;
    Node *b = o.head_.next;
    Node *be = &o.head_;
    if (size_ == 0)
    {
      head_.next = b;
      head_.prev = o.head_.prev;
      head_.next->prev = &head_;
      head_.prev->next = &head_;
      o.head_.next = &o.head_;
      o.head_.prev = &o.head_;
    }
    else if (o.size_ == 0)
    {
      o.head_.next = a;
      o.head_.prev = head_.prev;
      o.head_.next->prev = &o.head_;
      o.head_.prev->next = &o.head_;
      head_.next = &head_;
      head_.prev = &head_;
    }
    else
    {
      head_.next = b;
      b->prev = &head_;
      head_.prev = o.head_.prev;
      head_.prev->next = &head_;
      o.head_.next = a;
      a->prev = &o.head_;
      o.head_.prev = ae->prev;
      o.head_.prev->next = &o.head_;
    }
    std::swap(size_, o.size_);
  }
};

/* ---- ordered map/set (AVL tree) ---- */
template <class T>
struct less
{
  bool operator()(const T &a, const T &b) const { return a < b; }
};

template <class Key, class Value, class KeyOfValue, class Compare>
class _tree
{
public:
  struct Node
  {
    Value value;
    Node *left;
    Node *right;
    Node *parent;
    int height;
    template <class... A>
    Node(A &&...a)
        : value(std::forward<A>(a)...), left(nullptr), right(nullptr),
          parent(nullptr), height(1) {}
  };
  typedef Key key_type;
  typedef Value value_type;
  typedef size_t size_type;
  typedef ptrdiff_t difference_type;
  Compare comp;

private:
  Node *root_;
  size_t size_;

  static int h(Node *n) { return n ? n->height : 0; }
  static void upd(Node *n)
  {
    if (n)
      n->height = 1 + (h(n->left) > h(n->right) ? h(n->left) : h(n->right));
  }
  static Node *leftmost(Node *n)
  {
    if (!n)
      return nullptr;
    while (n->left)
      n = n->left;
    return n;
  }
  static Node *rightmost(Node *n)
  {
    if (!n)
      return nullptr;
    while (n->right)
      n = n->right;
    return n;
  }
  static Node *successor(Node *n)
  {
    if (!n)
      return nullptr;
    if (n->right)
      return leftmost(n->right);
    while (n->parent && n == n->parent->right)
      n = n->parent;
    return n->parent;
  }
  static Node *predecessor(Node *n)
  {
    if (!n)
      return nullptr;
    if (n->left)
      return rightmost(n->left);
    while (n->parent && n == n->parent->left)
      n = n->parent;
    return n->parent;
  }
  void rotate_left(Node *x)
  {
    Node *y = x->right;
    if (!y)
      return;
    x->right = y->left;
    if (y->left)
      y->left->parent = x;
    y->parent = x->parent;
    if (!x->parent)
      root_ = y;
    else if (x == x->parent->left)
      x->parent->left = y;
    else
      x->parent->right = y;
    y->left = x;
    x->parent = y;
    upd(x);
    upd(y);
  }
  void rotate_right(Node *x)
  {
    Node *y = x->left;
    if (!y)
      return;
    x->left = y->right;
    if (y->right)
      y->right->parent = x;
    y->parent = x->parent;
    if (!x->parent)
      root_ = y;
    else if (x == x->parent->left)
      x->parent->left = y;
    else
      x->parent->right = y;
    y->right = x;
    x->parent = y;
    upd(x);
    upd(y);
  }
  void rebalance(Node *n)
  {
    while (n)
    {
      upd(n);
      int bf = h(n->left) - h(n->right);
      if (bf > 1)
      {
        if (h(n->left->left) < h(n->left->right))
          rotate_left(n->left);
        Node *newroot = n->left;
        rotate_right(n);
        n = newroot->parent;
      }
      else if (bf < -1)
      {
        if (h(n->right->right) < h(n->right->left))
          rotate_right(n->right);
        Node *newroot = n->right;
        rotate_left(n);
        n = newroot->parent;
      }
      else
      {
        n = n->parent;
      }
    }
  }
  static const Key &key_of(const Node *n) { return KeyOfValue()(n->value); }

  const Key &key_of_value(const Value &v) const { return KeyOfValue()(v); }

  Node *find_node(const Key &k) const
  {
    Node *n = root_;
    while (n)
    {
      const Key &nk = key_of(n);
      if (comp(k, nk))
        n = n->left;
      else if (comp(nk, k))
        n = n->right;
      else
        return n;
    }
    return nullptr;
  }

public:
  template <class ValuePtr, class NodePtr>
  class _iter
  {
  public:
    typedef value_type value_t;
    typedef ptrdiff_t difference_type;
    typedef ValuePtr pointer;
    typedef typename conditional<is_const<remove_pointer_t<ValuePtr>>::value,
        const value_type &, value_type &>::type reference;
    Node *p;
    _iter() : p(nullptr) {}
    explicit _iter(Node *n) : p(n) {}
    template <class VP, class NP>
    _iter(const _iter<VP, NP> &o, typename enable_if<!is_same<VP, ValuePtr>::value, int>::type = 0) : p(o.p) {}
    template <class VP, class NP>
    _iter &operator=(const _iter<VP, NP> &o)
    {
      p = o.p;
      return *this;
    }
    _iter(const _iter &) = default;
    _iter &operator=(const _iter &) = default;
    reference operator*() const { return p->value; }
    pointer operator->() const { return &p->value; }
    _iter &operator++()
    {
      p = _tree::successor(p);
      return *this;
    }
    _iter operator++(int)
    {
      _iter tmp(*this);
      p = _tree::successor(p);
      return tmp;
    }
    _iter &operator--()
    {
      p = _tree::predecessor(p);
      return *this;
    }
    _iter operator--(int)
    {
      _iter tmp(*this);
      --(*this);
      return tmp;
    }
    bool operator==(const _iter &o) const { return p == o.p; }
    bool operator!=(const _iter &o) const { return p != o.p; }
  };

public:
  typedef _iter<Value *, Node *> iterator;
  typedef _iter<const Value *, const Node *> const_iterator;

  _tree() : comp(), root_(nullptr), size_(0) {}
  explicit _tree(const Compare &c) : comp(c), root_(nullptr), size_(0) {}
  template <class It>
  _tree(It first, It last, const Compare &c = Compare()) : comp(c), root_(nullptr), size_(0)
  {
    for (; first != last; ++first)
      insert(*first);
  }
  _tree(const _tree &o) : comp(o.comp), root_(nullptr), size_(0)
  {
    for (const_iterator it = o.begin(); it != o.end(); ++it)
      insert(*it);
  }
  _tree(_tree &&o) noexcept : comp(o.comp), root_(o.root_), size_(o.size_)
  {
    o.root_ = nullptr;
    o.size_ = 0;
  }
  ~_tree() { clear(); }
  _tree &operator=(const _tree &o)
  {
    if (this != &o)
    {
      clear();
      comp = o.comp;
      for (const_iterator it = o.begin(); it != o.end(); ++it)
        insert(*it);
    }
    return *this;
  }
  _tree &operator=(_tree &&o) noexcept
  {
    if (this != &o)
    {
      clear();
      root_ = o.root_;
      size_ = o.size_;
      comp = o.comp;
      o.root_ = nullptr;
      o.size_ = 0;
    }
    return *this;
  }

  iterator begin() { return iterator(leftmost(root_)); }
  const_iterator begin() const { return const_iterator(leftmost(root_)); }
  iterator end() { return iterator(nullptr); }
  const_iterator end() const { return const_iterator(nullptr); }
  iterator find(const Key &k) { return iterator(find_node(k)); }
  const_iterator find(const Key &k) const { return const_iterator(find_node(k)); }
  size_t count(const Key &k) const { return find_node(k) ? 1 : 0; }
  size_t size() const noexcept { return size_; }
  bool empty() const noexcept { return size_ == 0; }
  void clear()
  {
    // Iterative post-order destruction.
    Node *n = root_;
    while (n)
    {
      if (n->left)
      {
        Node *l = n->left;
        n->left = nullptr;
        n = l;
      }
      else if (n->right)
      {
        Node *r = n->right;
        n->right = nullptr;
        n = r;
      }
      else
      {
        Node *p = n->parent;
        if (p && p->left == n)
          p->left = nullptr;
        else if (p)
          p->right = nullptr;
        delete n;
        n = p;
      }
    }
    root_ = nullptr;
    size_ = 0;
  }

  template <class... Args>
  pair<iterator, bool> emplace(Args &&...args)
  {
    Node *n = new Node(std::forward<Args>(args)...);
    const Key &k = key_of(n);
    if (!root_)
    {
      root_ = n;
      size_ = 1;
      return pair<iterator, bool>(iterator(n), true);
    }
    Node *cur = root_;
    for (;;)
    {
      const Key &ck = key_of(cur);
      if (comp(k, ck))
      {
        if (!cur->left)
        {
          cur->left = n;
          n->parent = cur;
          break;
        }
        cur = cur->left;
      }
      else if (comp(ck, k))
      {
        if (!cur->right)
        {
          cur->right = n;
          n->parent = cur;
          break;
        }
        cur = cur->right;
      }
      else
      {
        Node *existing = cur;
        delete n;
        return pair<iterator, bool>(iterator(existing), false);
      }
    }
    ++size_;
    rebalance(n->parent);
    return pair<iterator, bool>(iterator(n), true);
  }
  pair<iterator, bool> insert(const Value &v) { return emplace(v); }
  pair<iterator, bool> insert(Value &&v) { return emplace(std::move(v)); }

  iterator erase(const Key &k)
  {
    Node *n = find_node(k);
    if (!n)
      return end();
    iterator ret(successor(n));
    _erase_node(n);
    return ret;
  }
  iterator erase(const_iterator pos)
  {
    if (pos.p == nullptr)
      return end();
    iterator ret(successor(pos.p));
    _erase_node(pos.p);
    return ret;
  }

  iterator lower_bound(const Key &k)
  {
    Node *n = root_;
    Node *best = nullptr;
    while (n)
    {
      if (!comp(key_of(n), k))
      {
        best = n;
        n = n->left;
      }
      else
        n = n->right;
    }
    return iterator(best);
  }
  const_iterator lower_bound(const Key &k) const
  {
    return const_cast<_tree *>(this)->lower_bound(k);
  }
  iterator upper_bound(const Key &k)
  {
    Node *n = root_;
    Node *best = nullptr;
    while (n)
    {
      if (comp(k, key_of(n)))
      {
        best = n;
        n = n->left;
      }
      else
        n = n->right;
    }
    return iterator(best);
  }
  const_iterator upper_bound(const Key &k) const
  {
    return const_cast<_tree *>(this)->upper_bound(k);
  }
  Compare key_comp() const { return comp; }

  void swap(_tree &o)
  {
    std::swap(root_, o.root_);
    std::swap(size_, o.size_);
    std::swap(comp, o.comp);
  }

private:
  void replace_child(Node *parent, Node *oldc, Node *newc)
  {
    if (!parent)
      root_ = newc;
    else if (parent->left == oldc)
      parent->left = newc;
    else
      parent->right = newc;
  }
  void _erase_node(Node *z)
  {
    if (!z->left || !z->right)
    {
      Node *child = z->left ? z->left : z->right;
      Node *p = z->parent;
      replace_child(p, z, child);
      if (child)
        child->parent = p;
      delete z;
      --size_;
      rebalance(p);
      return;
    }
    Node *y = leftmost(z->right);
    if (y == z->right)
    {
      Node *p = z->parent;
      replace_child(p, z, y);
      y->parent = p;
      y->left = z->left;
      y->left->parent = y;
      // y->right stays the same
      upd(y);
      delete z;
      --size_;
      rebalance(y);
    }
    else
    {
      Node *yp = y->parent;
      yp->left = y->right;
      if (y->right)
        y->right->parent = yp;
      Node *p = z->parent;
      replace_child(p, z, y);
      y->parent = p;
      y->left = z->left;
      y->left->parent = y;
      y->right = z->right;
      y->right->parent = y;
      upd(y);
      delete z;
      --size_;
      rebalance(yp);
      rebalance(y);
    }
  }
};

template <class Key, class T, class Compare = std::less<Key>>
class map
{
  struct PairKey
  {
    const Key &operator()(const pair<const Key, T> &p) const { return p.first; }
  };
  typedef pair<const Key, T> value_type_;
  typedef _tree<Key, value_type_, PairKey, Compare> tree_type;
  tree_type tree_;

public:
  typedef Key key_type;
  typedef T mapped_type;
  typedef value_type_ value_type;
  typedef Compare key_compare;
  typedef typename tree_type::iterator iterator;
  typedef typename tree_type::const_iterator const_iterator;
  typedef size_t size_type;

  map() : tree_() {}
  explicit map(const Compare &c) : tree_(c) {}
  template <class It>
  map(It f, It l, const Compare &c = Compare()) : tree_(f, l, c) {}
  map(std::initializer_list<value_type> il, const Compare &c = Compare()) : tree_(c)
  {
    for (const value_type *p = il.begin(); p != il.end(); ++p)
      tree_.insert(*p);
  }
  map(const map &) = default;
  map(map &&) noexcept = default;
  map &operator=(const map &) = default;
  map &operator=(map &&) noexcept = default;

  iterator begin() { return tree_.begin(); }
  const_iterator begin() const { return tree_.begin(); }
  iterator end() { return tree_.end(); }
  const_iterator end() const { return tree_.end(); }
  iterator find(const Key &k) { return tree_.find(k); }
  const_iterator find(const Key &k) const { return tree_.find(k); }
  size_t count(const Key &k) const { return tree_.count(k); }
  size_t size() const noexcept { return tree_.size(); }
  bool empty() const noexcept { return tree_.empty(); }
  void clear() { tree_.clear(); }
  iterator erase(const Key &k) { return tree_.erase(k); }
  iterator erase(const_iterator it) { return tree_.erase(it); }
  iterator lower_bound(const Key &k) { return tree_.lower_bound(k); }
  const_iterator lower_bound(const Key &k) const { return tree_.lower_bound(k); }
  iterator upper_bound(const Key &k) { return tree_.upper_bound(k); }
  const_iterator upper_bound(const Key &k) const { return tree_.upper_bound(k); }
  pair<iterator, bool> insert(const value_type &v) { return tree_.insert(v); }
  pair<iterator, bool> insert(value_type &&v) { return tree_.insert(std::move(v)); }
  template <class... Args>
  pair<iterator, bool> emplace(Args &&...args)
  {
    return tree_.emplace(std::forward<Args>(args)...);
  }
  T &operator[](const Key &k)
  {
    iterator it = find(k);
    if (it != end())
      return it->second;
    pair<iterator, bool> r = tree_.emplace(k, T());
    return r.first->second;
  }
  T &at(const Key &k)
  {
    iterator it = find(k);
    if (it == end())
      __builtin_abort();
    return it->second;
  }
  const T &at(const Key &k) const
  {
    const_iterator it = find(k);
    if (it == end())
      __builtin_abort();
    return it->second;
  }
  void swap(map &o) { tree_.swap(o.tree_); }
  const_iterator cbegin() const { return tree_.begin(); }
  const_iterator cend() const { return tree_.end(); }
};

template <class Key, class Compare = std::less<Key>>
class set
{
  struct SelfKey
  {
    const Key &operator()(const Key &k) const { return k; }
  };
  typedef _tree<Key, Key, SelfKey, Compare> tree_type;

public:
  typedef Key key_type;
  typedef Key value_type;
  typedef Compare key_compare;
  typedef typename tree_type::const_iterator iterator;
  typedef typename tree_type::const_iterator const_iterator;
  typedef size_t size_type;

private:
  tree_type tree_;

public:
  set() : tree_() {}
  explicit set(const Compare &c) : tree_(c) {}
  template <class It>
  set(It f, It l, const Compare &c = Compare()) : tree_(f, l, c) {}
  set(std::initializer_list<Key> il, const Compare &c = Compare()) : tree_(c)
  {
    for (const Key *p = il.begin(); p != il.end(); ++p)
      tree_.insert(*p);
  }
  set(const set &) = default;
  set(set &&) noexcept = default;
  set &operator=(const set &) = default;
  set &operator=(set &&) noexcept = default;

  iterator begin() const { return tree_.begin(); }
  iterator end() const { return tree_.end(); }
  const_iterator cbegin() const { return tree_.begin(); }
  const_iterator cend() const { return tree_.end(); }
  iterator find(const Key &k) const { return tree_.find(k); }
  size_t count(const Key &k) const { return tree_.count(k); }
  size_t size() const noexcept { return tree_.size(); }
  bool empty() const noexcept { return tree_.empty(); }
  void clear() { tree_.clear(); }
  iterator erase(const Key &k) { return tree_.erase(k); }
  iterator erase(iterator it) { return tree_.erase(it); }
  iterator lower_bound(const Key &k) const { return tree_.lower_bound(k); }
  iterator upper_bound(const Key &k) const { return tree_.upper_bound(k); }
  pair<iterator, bool> insert(const Key &k)
  {
    pair<typename tree_type::iterator, bool> r = tree_.insert(k);
    return pair<iterator, bool>(iterator(r.first), r.second);
  }
  pair<iterator, bool> insert(Key &&k)
  {
    pair<typename tree_type::iterator, bool> r = tree_.insert(std::move(k));
    return pair<iterator, bool>(iterator(r.first), r.second);
  }
  template <class... Args>
  pair<iterator, bool> emplace(Args &&...args)
  {
    pair<typename tree_type::iterator, bool> r = tree_.emplace(std::forward<Args>(args)...);
    return pair<iterator, bool>(iterator(r.first), r.second);
  }
  void swap(set &o) { tree_.swap(o.tree_); }
};

/* ---- unique_ptr ---- */
template <class T>
struct default_delete
{
  constexpr default_delete() noexcept = default;
  template <class U,
            typename enable_if<is_convertible<U *, T *>::value, int>::type = 0>
  default_delete(const default_delete<U> &) noexcept {}
  void operator()(T *p) const
  {
    delete p;
  }
};
template <class T>
struct default_delete<T[]>
{
  constexpr default_delete() noexcept = default;
  template <class U,
            typename enable_if<is_convertible<U *, T *>::value, int>::type = 0>
  default_delete(const default_delete<U[]> &) noexcept {}
  void operator()(T *p) const
  {
    delete[] p;
  }
};

template <class T, class D = default_delete<T>>
class unique_ptr
{
public:
  typedef T *pointer;
  typedef T element_type;
  typedef D deleter_type;

private:
  pointer ptr_;
  deleter_type del_;

  template <class U, class E>
  using enable_conv = typename enable_if<
      is_convertible<typename unique_ptr<U, E>::pointer, pointer>::value &&
      is_convertible<E, deleter_type>::value, int>::type;

public:
  constexpr unique_ptr() noexcept : ptr_(nullptr), del_() {}
  constexpr unique_ptr(nullptr_t) noexcept : ptr_(nullptr), del_() {}
  constexpr unique_ptr(pointer p) noexcept : ptr_(p), del_() {}
  unique_ptr(pointer p, const deleter_type &d) noexcept : ptr_(p), del_(d) {}
  unique_ptr(pointer p, deleter_type &&d) noexcept : ptr_(p), del_(std::move(d)) {}
  unique_ptr(unique_ptr &&u) noexcept : ptr_(u.ptr_), del_(std::move(u.del_))
  {
    u.ptr_ = nullptr;
  }
  template <class U, class E, enable_conv<U, E> = 0>
  unique_ptr(unique_ptr<U, E> &&u) noexcept
      : ptr_(u.release()), del_(std::move(u.get_deleter())) {}
  unique_ptr(const unique_ptr &) = delete;
  unique_ptr &operator=(const unique_ptr &) = delete;
  ~unique_ptr()
  {
    if (ptr_)
      del_(ptr_);
    ptr_ = nullptr;
  }
  unique_ptr &operator=(unique_ptr &&u) noexcept
  {
    if (this != &u)
    {
      reset(u.release());
      del_ = std::move(u.del_);
    }
    return *this;
  }
  template <class U, class E, enable_conv<U, E> = 0>
  unique_ptr &operator=(unique_ptr<U, E> &&u) noexcept
  {
    reset(u.release());
    del_ = std::move(u.get_deleter());
    return *this;
  }
  unique_ptr &operator=(nullptr_t) noexcept
  {
    reset();
    return *this;
  }
  pointer get() const noexcept { return ptr_; }
  pointer release() noexcept
  {
    pointer p = ptr_;
    ptr_ = nullptr;
    return p;
  }
  void reset(pointer p = nullptr) noexcept
  {
    if (ptr_)
      del_(ptr_);
    ptr_ = p;
  }
  void swap(unique_ptr &u) noexcept
  {
    std::swap(ptr_, u.ptr_);
    std::swap(del_, u.del_);
  }
  deleter_type &get_deleter() noexcept { return del_; }
  const deleter_type &get_deleter() const noexcept { return del_; }
  pointer operator->() const noexcept { return ptr_; }
  element_type &operator*() const noexcept { return *ptr_; }
  explicit operator bool() const noexcept { return ptr_ != nullptr; }
};
template <class T, class D>
bool operator==(const unique_ptr<T, D> &a, nullptr_t) noexcept { return !a; }
template <class T, class D>
bool operator!=(const unique_ptr<T, D> &a, nullptr_t) noexcept { return static_cast<bool>(a); }

template <class T, class... Args>
unique_ptr<T> make_unique(Args &&...args)
{
  return unique_ptr<T>(new T(std::forward<Args>(args)...));
}
template <class T>
unique_ptr<T> make_unique(size_t n)
{
  return unique_ptr<T>(new typename remove_extent<T>::type[n]());
}

/* ---- function ---- */
template <class R, class... Args>
class function;

template <class R, class... Args>
class function<R(Args...)>
{
  struct base
  {
    virtual ~base() {}
    virtual R call(Args...) = 0;
    virtual base *clone() const = 0;
  };
  template <class F>
  struct model : base
  {
    F f;
    explicit model(F &&fun) : f(std::forward<F>(fun)) {}
    explicit model(const F &fun) : f(fun) {}
    R call(Args... args) override { return f(std::forward<Args>(args)...); }
    base *clone() const override { return new model<F>(f); }
  };
  base *p_;

public:
  function() noexcept : p_(nullptr) {}
  function(nullptr_t) noexcept : p_(nullptr) {}
  template <class F>
  function(F f) : p_(nullptr)
  {
    typedef typename decay<F>::type DF;
    p_ = new model<DF>(std::forward<F>(f));
  }
  function(const function &o) : p_(o.p_ ? o.p_->clone() : nullptr) {}
  function(function &&o) noexcept : p_(o.p_) { o.p_ = nullptr; }
  ~function()
  {
    if (p_)
      delete p_;
    p_ = nullptr;
  }
  function &operator=(const function &o)
  {
    if (this != &o)
    {
      function tmp(o);
      swap(tmp);
    }
    return *this;
  }
  function &operator=(function &&o) noexcept
  {
    if (this != &o)
    {
      if (p_)
        delete p_;
      p_ = o.p_;
      o.p_ = nullptr;
    }
    return *this;
  }
  function &operator=(nullptr_t) noexcept
  {
    if (p_)
      delete p_;
    p_ = nullptr;
    return *this;
  }
  R operator()(Args... args) const
  {
    if (!p_)
      __builtin_abort();
    return p_->call(std::forward<Args>(args)...);
  }
  explicit operator bool() const noexcept { return p_ != nullptr; }
  void swap(function &o) noexcept { std::swap(p_, o.p_); }
};

/* ---- numeric_limits ---- */
template <class T>
class numeric_limits
{
public:
  static constexpr bool is_specialized = false;
  static constexpr bool is_signed = false;
  static constexpr bool is_integer = false;
  static constexpr bool is_floating_point = false;
  static constexpr bool is_exact = false;
  static constexpr int radix = 0;
  static constexpr int digits = 0;
  static constexpr int digits10 = 0;
  static constexpr T min() noexcept { return T(); }
  static constexpr T max() noexcept { return T(); }
  static constexpr T lowest() noexcept { return T(); }
  static constexpr T epsilon() noexcept { return T(); }
  static constexpr T infinity() noexcept { return T(); }
  static constexpr T quiet_NaN() noexcept { return T(); }
};

#define __CSOS_NUM_LIMIT_INT(T, MINV, MAXV, SIGNEDV, DIG) \
  template <> class numeric_limits<T> \
  { \
  public: \
    static constexpr bool is_specialized = true; \
    static constexpr bool is_signed = SIGNEDV; \
    static constexpr bool is_integer = true; \
    static constexpr bool is_exact = true; \
    static constexpr int radix = 2; \
    static constexpr int digits = DIG; \
    static constexpr int digits10 = (DIG * 3) / 10; \
    static constexpr T min() noexcept { return (MINV); } \
    static constexpr T max() noexcept { return (MAXV); } \
    static constexpr T lowest() noexcept { return (MINV); } \
    static constexpr T epsilon() noexcept { return 0; } \
  };

__CSOS_NUM_LIMIT_INT(bool, false, true, false, 1)
__CSOS_NUM_LIMIT_INT(char, CHAR_MIN, CHAR_MAX, true, 7)
__CSOS_NUM_LIMIT_INT(signed char, SCHAR_MIN, SCHAR_MAX, true, 7)
__CSOS_NUM_LIMIT_INT(unsigned char, 0, UCHAR_MAX, false, 8)
__CSOS_NUM_LIMIT_INT(short, SHRT_MIN, SHRT_MAX, true, 15)
__CSOS_NUM_LIMIT_INT(unsigned short, 0, USHRT_MAX, false, 16)
__CSOS_NUM_LIMIT_INT(int, INT_MIN, INT_MAX, true, 31)
__CSOS_NUM_LIMIT_INT(unsigned int, 0, UINT_MAX, false, 32)
__CSOS_NUM_LIMIT_INT(long, LONG_MIN, LONG_MAX, true, 63)
__CSOS_NUM_LIMIT_INT(unsigned long, 0, ULONG_MAX, false, 64)
__CSOS_NUM_LIMIT_INT(long long, LLONG_MIN, LLONG_MAX, true, 63)
__CSOS_NUM_LIMIT_INT(unsigned long long, 0, ULLONG_MAX, false, 64)
#undef __CSOS_NUM_LIMIT_INT

template <>
class numeric_limits<float>
{
public:
  static constexpr bool is_specialized = true;
  static constexpr bool is_signed = true;
  static constexpr bool is_integer = false;
  static constexpr bool is_floating_point = true;
  static constexpr int radix = 2;
  static constexpr int digits = FLT_MANT_DIG;
  static constexpr int digits10 = FLT_DIG;
  static constexpr float min() noexcept { return FLT_MIN; }
  static constexpr float max() noexcept { return FLT_MAX; }
  static constexpr float lowest() noexcept { return -FLT_MAX; }
  static constexpr float epsilon() noexcept { return FLT_EPSILON; }
  static constexpr float infinity() noexcept { return __builtin_inff(); }
  static constexpr float quiet_NaN() noexcept { return __builtin_nanf(""); }
};
template <>
class numeric_limits<double>
{
public:
  static constexpr bool is_specialized = true;
  static constexpr bool is_signed = true;
  static constexpr bool is_integer = false;
  static constexpr bool is_floating_point = true;
  static constexpr int radix = 2;
  static constexpr int digits = DBL_MANT_DIG;
  static constexpr int digits10 = DBL_DIG;
  static constexpr double min() noexcept { return DBL_MIN; }
  static constexpr double max() noexcept { return DBL_MAX; }
  static constexpr double lowest() noexcept { return -DBL_MAX; }
  static constexpr double epsilon() noexcept { return DBL_EPSILON; }
  static constexpr double infinity() noexcept { return __builtin_inf(); }
  static constexpr double quiet_NaN() noexcept { return __builtin_nan(""); }
};
template <>
class numeric_limits<long double>
{
public:
  static constexpr bool is_specialized = true;
  static constexpr bool is_signed = true;
  static constexpr bool is_integer = false;
  static constexpr bool is_floating_point = true;
  static constexpr int radix = 2;
  static constexpr int digits = LDBL_MANT_DIG;
  static constexpr int digits10 = LDBL_DIG;
  static constexpr long double min() noexcept { return LDBL_MIN; }
  static constexpr long double max() noexcept { return LDBL_MAX; }
  static constexpr long double lowest() noexcept { return -LDBL_MAX; }
  static constexpr long double epsilon() noexcept { return LDBL_EPSILON; }
  static constexpr long double infinity() noexcept { return __builtin_infl(); }
  static constexpr long double quiet_NaN() noexcept { return __builtin_nanl(""); }
};

/* ---- sstream (minimal) ---- */
class ostringstream
{
protected:
  string buf_;

public:
  ostringstream() : buf_() {}
  explicit ostringstream(const string &s) : buf_(s) {}
  ostringstream &operator<<(const string &s) { buf_ += s; return *this; }
  ostringstream &operator<<(const char *s) { if (s) buf_ += s; return *this; }
  ostringstream &operator<<(char c) { buf_ += c; return *this; }
  ostringstream &operator<<(int v) { char b[32]; snprintf(b, sizeof b, "%d", v); buf_ += b; return *this; }
  ostringstream &operator<<(unsigned int v) { char b[32]; snprintf(b, sizeof b, "%u", v); buf_ += b; return *this; }
  ostringstream &operator<<(long v) { char b[32]; snprintf(b, sizeof b, "%ld", v); buf_ += b; return *this; }
  ostringstream &operator<<(unsigned long v) { char b[32]; snprintf(b, sizeof b, "%lu", v); buf_ += b; return *this; }
  ostringstream &operator<<(long long v) { char b[32]; snprintf(b, sizeof b, "%lld", v); buf_ += b; return *this; }
  ostringstream &operator<<(unsigned long long v) { char b[32]; snprintf(b, sizeof b, "%llu", v); buf_ += b; return *this; }
  ostringstream &operator<<(double v) { char b[64]; snprintf(b, sizeof b, "%g", v); buf_ += b; return *this; }
  ostringstream &operator<<(float v) { char b[64]; snprintf(b, sizeof b, "%g", (double)v); buf_ += b; return *this; }
  ostringstream &operator<<(const void *p) { char b[32]; snprintf(b, sizeof b, "%p", p); buf_ += b; return *this; }
  ostringstream &operator<<(bool v) { buf_ += v ? "1" : "0"; return *this; }
  string str() const { return buf_; }
  void str(const string &s) { buf_ = s; }
  bool good() const { return true; }
  bool eof() const { return false; }
  bool fail() const { return false; }
  bool bad() const { return false; }
  void clear() { buf_.clear(); }
};

class istringstream
{
protected:
  string buf_;
  size_t pos_;

public:
  istringstream() : buf_(), pos_(0) {}
  explicit istringstream(const string &s) : buf_(s), pos_(0) {}
  explicit istringstream(const char *s) : buf_(s ? s : ""), pos_(0) {}
  string str() const { return buf_; }
  void str(const string &s) { buf_ = s; pos_ = 0; }
  bool good() const { return pos_ < buf_.size(); }
  bool eof() const { return pos_ >= buf_.size(); }
  bool fail() const { return false; }
  bool bad() const { return false; }
  void clear() { pos_ = 0; buf_.clear(); }
  istringstream &operator>>(string &s)
  {
    while (pos_ < buf_.size() && (buf_[pos_] == ' ' || buf_[pos_] == '\t' || buf_[pos_] == '\n' || buf_[pos_] == '\r'))
      ++pos_;
    if (pos_ >= buf_.size())
    {
      s.clear();
      return *this;
    }
    size_t start = pos_;
    while (pos_ < buf_.size() && !(buf_[pos_] == ' ' || buf_[pos_] == '\t' || buf_[pos_] == '\n' || buf_[pos_] == '\r'))
      ++pos_;
    s = buf_.substr(start, pos_ - start);
    return *this;
  }
  istringstream &operator>>(char &c)
  {
    if (pos_ < buf_.size())
      c = buf_[pos_++];
    return *this;
  }
  istringstream &operator>>(int &v)
  {
    string tok;
    (*this) >> tok;
    v = tok.empty() ? 0 : atoi(tok.c_str());
    return *this;
  }
  istringstream &operator>>(unsigned &v)
  {
    string tok;
    (*this) >> tok;
    v = tok.empty() ? 0 : (unsigned)strtoul(tok.c_str(), nullptr, 10);
    return *this;
  }
};

class stringstream : public istringstream
{
public:
  stringstream() : istringstream() {}
  explicit stringstream(const string &s) : istringstream(s) {}
  explicit stringstream(const char *s) : istringstream(s) {}
  using istringstream::operator>>;
  stringstream &operator<<(const string &s) { buf_ += s; return *this; }
  stringstream &operator<<(const char *s) { if (s) buf_ += s; return *this; }
  stringstream &operator<<(char c) { buf_ += c; return *this; }
  stringstream &operator<<(int v) { char b[32]; snprintf(b, sizeof b, "%d", v); buf_ += b; return *this; }
  stringstream &operator<<(unsigned int v) { char b[32]; snprintf(b, sizeof b, "%u", v); buf_ += b; return *this; }
  stringstream &operator<<(long v) { char b[32]; snprintf(b, sizeof b, "%ld", v); buf_ += b; return *this; }
  stringstream &operator<<(unsigned long v) { char b[32]; snprintf(b, sizeof b, "%lu", v); buf_ += b; return *this; }
  stringstream &operator<<(double v) { char b[64]; snprintf(b, sizeof b, "%g", v); buf_ += b; return *this; }
};

/* ---- string/stdio convenience helpers ---- */
inline string to_string(int v) { char b[32]; snprintf(b, sizeof b, "%d", v); return string(b); }
inline string to_string(unsigned v) { char b[32]; snprintf(b, sizeof b, "%u", v); return string(b); }
inline string to_string(long v) { char b[32]; snprintf(b, sizeof b, "%ld", v); return string(b); }
inline string to_string(unsigned long v) { char b[32]; snprintf(b, sizeof b, "%lu", v); return string(b); }
inline string to_string(long long v) { char b[32]; snprintf(b, sizeof b, "%lld", v); return string(b); }
inline string to_string(unsigned long long v) { char b[32]; snprintf(b, sizeof b, "%llu", v); return string(b); }
inline string to_string(double v) { char b[64]; snprintf(b, sizeof b, "%g", v); return string(b); }

/* ---- math helpers ---- */
template <class T>
T abs(T v) { return v < 0 ? -v : v; }
inline double log2(double x) { return __builtin_log2(x); }
inline float log2(float x) { return __builtin_log2f(x); }
inline long double log2(long double x) { return __builtin_log2l(x); }
inline double sqrt(double x) { return __builtin_sqrt(x); }
inline double floor(double x) { return __builtin_floor(x); }
inline double ceil(double x) { return __builtin_ceil(x); }
inline double fabs(double x) { return __builtin_fabs(x); }
inline double pow(double x, double y) { return __builtin_pow(x, y); }

/* ---- std::begin/end for containers ---- */
template <class C>
auto begin(C &c) -> decltype(c.begin()) { return c.begin(); }
template <class C>
auto begin(const C &c) -> decltype(c.begin()) { return c.begin(); }
template <class C>
auto end(C &c) -> decltype(c.end()) { return c.end(); }
template <class C>
auto end(const C &c) -> decltype(c.end()) { return c.end(); }
template <class T, size_t N>
T *begin(T (&a)[N]) { return a; }
template <class T, size_t N>
T *end(T (&a)[N]) { return a + N; }

} /* namespace std */

#endif /* __CSOS_CXX_HPP */
