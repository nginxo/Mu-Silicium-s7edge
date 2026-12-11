/* Simboli intrinseci MSVC richiesti da vhfkm.lib (compilata con cl): li forniamo noi con clang. */
long shim_cmpxchg(volatile long *D, long E, long C) __asm__("_InterlockedCompareExchange");
long shim_dec(volatile long *D) __asm__("_InterlockedDecrement");
long shim_inc(volatile long *D) __asm__("_InterlockedIncrement");
long shim_xchg(volatile long *D, long V) __asm__("_InterlockedExchange");
void shim_push(void) __asm__("__security_push_cookie");
void shim_pop(void) __asm__("__security_pop_cookie");
long shim_cmpxchg(volatile long *D, long E, long C) { __atomic_compare_exchange_n(D, &C, E, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return C; }
long shim_dec(volatile long *D) { return __atomic_sub_fetch(D, 1, __ATOMIC_SEQ_CST); }
long shim_inc(volatile long *D) { return __atomic_add_fetch(D, 1, __ATOMIC_SEQ_CST); }
long shim_xchg(volatile long *D, long V) { return __atomic_exchange_n(D, V, __ATOMIC_SEQ_CST); }
void shim_push(void) {}
void shim_pop(void) {}
